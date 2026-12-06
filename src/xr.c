/* The OpenXR side: see xr.h. Written from SDL's test/testgpu_spinning_cube_xr.c and the OpenXR 1.0 specification. */
#include "xr.h"
#include <SDL3/SDL_openxr.h>
#include <string.h>

/* ---------------------------------------------------------------- OpenXR's functions

   SDL loads the OpenXR loader and gives us xrGetInstanceProcAddr; every other function is looked up through it once the
   instance exists. X(name) lists each one we call, so the declaration and the lookup cannot drift apart. */
#define XR_FUNCTIONS \
  X(xrEnumerateViewConfigurationViews) X(xrEnumerateSwapchainImages) X(xrCreateReferenceSpace) X(xrDestroySpace) \
  X(xrDestroySession) X(xrPollEvent) X(xrBeginSession) X(xrEndSession) X(xrWaitFrame) X(xrBeginFrame) X(xrEndFrame) \
  X(xrLocateViews) X(xrAcquireSwapchainImage) X(xrWaitSwapchainImage) X(xrReleaseSwapchainImage) X(xrStringToPath) \
  X(xrCreateActionSet) X(xrCreateAction) X(xrSuggestInteractionProfileBindings) X(xrAttachSessionActionSets) \
  X(xrCreateActionSpace) X(xrSyncActions) X(xrGetActionStateFloat) X(xrGetActionStateVector2f) \
  X(xrGetActionStateBoolean) X(xrLocateSpace) X(xrResultToString) X(xrApplyHapticFeedback)
#define X(fn) static PFN_##fn p_##fn;
XR_FUNCTIONS
#undef X

static int load_functions(Xr *x) {
  PFN_xrGetInstanceProcAddr get = (PFN_xrGetInstanceProcAddr)SDL_OpenXR_GetXrGetInstanceProcAddr();
  if (!get) { SDL_Log("xr: no xrGetInstanceProcAddr: %s", SDL_GetError()); return -1; }
#define X(fn) if (XR_FAILED(get(x->instance, #fn, (PFN_xrVoidFunction *)&p_##fn))) { SDL_Log("xr: cannot find " #fn); return -1; }
  XR_FUNCTIONS
#undef X
  return 0;
}

/* Log a failed call with OpenXR's name for the error, and say whether it failed. */
static int failed(Xr *x, XrResult r, const char *what) {
  if (XR_SUCCEEDED(r)) return 0;
  char name[XR_MAX_RESULT_STRING_SIZE] = "?";
  if (p_xrResultToString) p_xrResultToString(x->instance, r, name);
  SDL_Log("xr: %s failed: %s (%d)", what, name, (int)r);
  return 1;
}

static XrPath path(Xr *x, const char *s) { XrPath p = XR_NULL_PATH; p_xrStringToPath(x->instance, s, &p); return p; }

/* ---------------------------------------------------------------- the controllers

   OpenXR does not report buttons by name. The program declares "actions" (a pose, a trigger, a stick ...) and suggests
   which input of each kind of controller drives them; the runtime picks the suggestion for the controller it has. Each
   action has a left and a right half (subaction paths), so one "trigger" action serves both hands. */

static XrAction make_action(Xr *x, const char *name, const char *label, XrActionType type) {
  XrActionCreateInfo ci = { XR_TYPE_ACTION_CREATE_INFO };
  ci.actionType = type;
  ci.countSubactionPaths = 2;
  ci.subactionPaths = x->hand_path;
  SDL_strlcpy(ci.actionName, name, sizeof ci.actionName);
  SDL_strlcpy(ci.localizedActionName, label, sizeof ci.localizedActionName);
  XrAction a = XR_NULL_HANDLE;
  failed(x, p_xrCreateAction(x->actions, &ci, &a), name);
  return a;
}

/* One controller's suggested bindings: a list of (action, input path) pairs. A runtime that does not know a profile, or
   one of its paths, refuses the whole list; that is logged and the other profiles still count. */
typedef struct { XrAction *action; const char *path; } Bind;
static void suggest(Xr *x, const char *profile, const Bind *b, int n) {
  XrActionSuggestedBinding s[16];
  for (int i = 0; i < n; i++) { s[i].action = *b[i].action; s[i].binding = path(x, b[i].path); }
  XrInteractionProfileSuggestedBinding sb = { XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING };
  sb.interactionProfile = path(x, profile);
  sb.countSuggestedBindings = (uint32_t)n;
  sb.suggestedBindings = s;
  XrResult r = p_xrSuggestInteractionProfileBindings(x->instance, &sb);
  if (XR_FAILED(r)) SDL_Log("xr: bindings for %s refused (%d); that controller will not work", profile, (int)r);
}

static int make_actions(Xr *x) {
  x->hand_path[HAND_LEFT] = path(x, "/user/hand/left");
  x->hand_path[HAND_RIGHT] = path(x, "/user/hand/right");
  XrActionSetCreateInfo si = { XR_TYPE_ACTION_SET_CREATE_INFO };
  SDL_strlcpy(si.actionSetName, "fez", sizeof si.actionSetName);
  SDL_strlcpy(si.localizedActionSetName, "FEZ", sizeof si.localizedActionSetName);
  if (failed(x, p_xrCreateActionSet(x->instance, &si, &x->actions), "xrCreateActionSet")) return -1;
  x->a_pose      = make_action(x, "hand_pose", "Hand pose", XR_ACTION_TYPE_POSE_INPUT);
  x->a_trigger   = make_action(x, "trigger", "Trigger", XR_ACTION_TYPE_FLOAT_INPUT);
  x->a_squeeze   = make_action(x, "squeeze", "Squeeze", XR_ACTION_TYPE_FLOAT_INPUT);
  x->a_stick     = make_action(x, "stick", "Thumbstick", XR_ACTION_TYPE_VECTOR2F_INPUT);
  x->a_primary   = make_action(x, "primary", "Lower face button", XR_ACTION_TYPE_BOOLEAN_INPUT);
  x->a_secondary = make_action(x, "secondary", "Upper face button", XR_ACTION_TYPE_BOOLEAN_INPUT);
  x->a_haptic    = make_action(x, "haptic", "Haptics", XR_ACTION_TYPE_VIBRATION_OUTPUT);   /* an output: we play pulses on it */

  /* the Valve Index ("knuckles") controllers: the first target */
  const Bind index[] = {
    { &x->a_pose, "/user/hand/left/input/grip/pose" },          { &x->a_pose, "/user/hand/right/input/grip/pose" },
    { &x->a_trigger, "/user/hand/left/input/trigger/value" },   { &x->a_trigger, "/user/hand/right/input/trigger/value" },
    { &x->a_squeeze, "/user/hand/left/input/squeeze/force" },   { &x->a_squeeze, "/user/hand/right/input/squeeze/force" },
    { &x->a_stick, "/user/hand/left/input/thumbstick" },        { &x->a_stick, "/user/hand/right/input/thumbstick" },
    { &x->a_primary, "/user/hand/left/input/a/click" },         { &x->a_primary, "/user/hand/right/input/a/click" },
    { &x->a_secondary, "/user/hand/left/input/b/click" },       { &x->a_secondary, "/user/hand/right/input/b/click" },
    { &x->a_haptic, "/user/hand/left/output/haptic" },          { &x->a_haptic, "/user/hand/right/output/haptic" } };
  suggest(x, "/interaction_profiles/valve/index_controller", index, (int)SDL_arraysize(index));
  /* Oculus Touch (Quest and Rift): the same, but the left hand's face buttons are X and Y */
  const Bind touch[] = {
    { &x->a_pose, "/user/hand/left/input/grip/pose" },          { &x->a_pose, "/user/hand/right/input/grip/pose" },
    { &x->a_trigger, "/user/hand/left/input/trigger/value" },   { &x->a_trigger, "/user/hand/right/input/trigger/value" },
    { &x->a_squeeze, "/user/hand/left/input/squeeze/value" },   { &x->a_squeeze, "/user/hand/right/input/squeeze/value" },
    { &x->a_stick, "/user/hand/left/input/thumbstick" },        { &x->a_stick, "/user/hand/right/input/thumbstick" },
    { &x->a_primary, "/user/hand/left/input/x/click" },         { &x->a_primary, "/user/hand/right/input/a/click" },
    { &x->a_secondary, "/user/hand/left/input/y/click" },       { &x->a_secondary, "/user/hand/right/input/b/click" },
    { &x->a_haptic, "/user/hand/left/output/haptic" },          { &x->a_haptic, "/user/hand/right/output/haptic" } };
  suggest(x, "/interaction_profiles/oculus/touch_controller", touch, (int)SDL_arraysize(touch));
  /* the plain profile every runtime has (and Monado's simulated controllers): a pose, a select button as the trigger */
  const Bind simple[] = {
    { &x->a_pose, "/user/hand/left/input/grip/pose" },          { &x->a_pose, "/user/hand/right/input/grip/pose" },
    { &x->a_trigger, "/user/hand/left/input/select/click" },    { &x->a_trigger, "/user/hand/right/input/select/click" },
    { &x->a_primary, "/user/hand/left/input/menu/click" },      { &x->a_primary, "/user/hand/right/input/menu/click" },
    { &x->a_haptic, "/user/hand/left/output/haptic" },          { &x->a_haptic, "/user/hand/right/output/haptic" } };
  suggest(x, "/interaction_profiles/khr/simple_controller", simple, (int)SDL_arraysize(simple));

  XrSessionActionSetsAttachInfo ai = { XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO };
  ai.countActionSets = 1;
  ai.actionSets = &x->actions;
  if (failed(x, p_xrAttachSessionActionSets(x->session, &ai), "xrAttachSessionActionSets")) return -1;

  for (int h = 0; h < 2; h++) {                                 /* a space that follows each hand's grip */
    XrActionSpaceCreateInfo ci = { XR_TYPE_ACTION_SPACE_CREATE_INFO };
    ci.action = x->a_pose;
    ci.subactionPath = x->hand_path[h];
    ci.poseInActionSpace.orientation.w = 1;
    if (failed(x, p_xrCreateActionSpace(x->session, &ci, &x->hand_space[h]), "xrCreateActionSpace")) return -1;
    x->hand[h].rot.w = 1;
  }
  return 0;
}

static float get_float(Xr *x, XrAction a, int h) {
  XrActionStateGetInfo gi = { XR_TYPE_ACTION_STATE_GET_INFO };
  gi.action = a; gi.subactionPath = x->hand_path[h];
  XrActionStateFloat st = { XR_TYPE_ACTION_STATE_FLOAT };
  return XR_SUCCEEDED(p_xrGetActionStateFloat(x->session, &gi, &st)) && st.isActive ? st.currentState : 0;
}
static int get_bool(Xr *x, XrAction a, int h) {
  XrActionStateGetInfo gi = { XR_TYPE_ACTION_STATE_GET_INFO };
  gi.action = a; gi.subactionPath = x->hand_path[h];
  XrActionStateBoolean st = { XR_TYPE_ACTION_STATE_BOOLEAN };
  return XR_SUCCEEDED(p_xrGetActionStateBoolean(x->session, &gi, &st)) && st.isActive && st.currentState;
}

/* Read both controllers for this frame: the buttons now, the poses at the moment the frame will be seen. */
static void read_hands(Xr *x) {
  XrActiveActionSet active = { x->actions, XR_NULL_PATH };
  XrActionsSyncInfo si = { XR_TYPE_ACTIONS_SYNC_INFO };
  si.countActiveActionSets = 1;
  si.activeActionSets = &active;
  XrResult r = p_xrSyncActions(x->session, &si);               /* XR_SESSION_NOT_FOCUSED is normal when unfocused */
  for (int h = 0; h < 2; h++) {
    XrHand *hand = &x->hand[h];
    if (r != XR_SUCCESS) { hand->valid = 0; hand->trigger = hand->squeeze = hand->stick_x = hand->stick_y = 0; hand->primary = hand->secondary = 0; continue; }
    hand->trigger = get_float(x, x->a_trigger, h);
    hand->squeeze = get_float(x, x->a_squeeze, h);
    hand->primary = get_bool(x, x->a_primary, h);
    hand->secondary = get_bool(x, x->a_secondary, h);
    XrActionStateGetInfo gi = { XR_TYPE_ACTION_STATE_GET_INFO };
    gi.action = x->a_stick; gi.subactionPath = x->hand_path[h];
    XrActionStateVector2f st = { XR_TYPE_ACTION_STATE_VECTOR2F };
    int ok = XR_SUCCEEDED(p_xrGetActionStateVector2f(x->session, &gi, &st)) && st.isActive;
    hand->stick_x = ok ? st.currentState.x : 0;
    hand->stick_y = ok ? st.currentState.y : 0;
    /* where the hand is, and how fast it moves (the velocity comes chained to the location) */
    XrSpaceVelocity vel = { XR_TYPE_SPACE_VELOCITY };
    XrSpaceLocation loc = { XR_TYPE_SPACE_LOCATION };
    loc.next = &vel;
    hand->valid = 0;
    if (XR_SUCCEEDED(p_xrLocateSpace(x->hand_space[h], x->local, x->frame.predictedDisplayTime, &loc)) &&
        (loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) && (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
      hand->valid = 1;
      hand->pos = v3(loc.pose.position.x, loc.pose.position.y, loc.pose.position.z);
      Quat q = { loc.pose.orientation.x, loc.pose.orientation.y, loc.pose.orientation.z, loc.pose.orientation.w };
      hand->rot = q;
      hand->vel_valid = (vel.velocityFlags & XR_SPACE_VELOCITY_LINEAR_VALID_BIT) != 0;
      hand->vel = hand->vel_valid ? v3(vel.linearVelocity.x, vel.linearVelocity.y, vel.linearVelocity.z) : v3(0, 0, 0);
    }
  }
}

/* A pulse on one controller. OpenXR plays it once, starting now; a new pulse on the same hand replaces one still playing.
   The frequency is left to the runtime (the Index's actuators and Touch's motors each have their own). */
void xr_buzz(Xr *x, int h, XrBuzz b) {
  if (!x->session || b.amplitude <= 0) return;
  XrHapticActionInfo hi = { XR_TYPE_HAPTIC_ACTION_INFO };
  hi.action = x->a_haptic;
  hi.subactionPath = x->hand_path[h];
  XrHapticVibration v = { XR_TYPE_HAPTIC_VIBRATION };
  v.amplitude = b.amplitude;
  v.duration = (XrDuration)(b.ms * 1e6);                          /* nanoseconds */
  v.frequency = XR_FREQUENCY_UNSPECIFIED;
  p_xrApplyHapticFeedback(x->session, &hi, (const XrHapticBaseHeader *)&v);
}

/* ---------------------------------------------------------------- the eyes' pictures */

static int make_swapchains(Xr *x) {
  XrViewConfigurationView vc[XR_MAX_EYES];
  for (int i = 0; i < XR_MAX_EYES; i++) { memset(&vc[i], 0, sizeof vc[i]); vc[i].type = XR_TYPE_VIEW_CONFIGURATION_VIEW; }
  uint32_t n = 0;
  if (failed(x, p_xrEnumerateViewConfigurationViews(x->instance, x->system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, XR_MAX_EYES, &n, vc), "xrEnumerateViewConfigurationViews")) return -1;
  x->neyes = (int)n;

  /* 1) the picture format: an 8-bit sRGB one if the runtime offers it (so the colours we write are the colours seen) */
  int nf = 0;
  SDL_GPUTextureFormat *formats = SDL_GetGPUXRSwapchainFormats(x->gpu, x->session, &nf);
  if (!formats || nf == 0) { SDL_Log("xr: no swapchain formats: %s", SDL_GetError()); return -1; }
  x->color_format = formats[0];
  for (int i = 0; i < nf; i++)
    if (formats[i] == SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB || formats[i] == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB) { x->color_format = formats[i]; break; }
  SDL_free(formats);
  x->depth_format = SDL_GPUTextureSupportsFormat(x->gpu, SDL_GPU_TEXTUREFORMAT_D24_UNORM, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)
                    ? SDL_GPU_TEXTUREFORMAT_D24_UNORM : SDL_GPU_TEXTUREFORMAT_D16_UNORM;   /* D16 is always there */

  /* 2) one swapchain (a small ring of pictures the runtime and we take turns with) and one depth buffer per eye */
  for (int i = 0; i < x->neyes; i++) {
    XrEye *e = &x->eye[i];
    e->w = (int)vc[i].recommendedImageRectWidth;
    e->h = (int)vc[i].recommendedImageRectHeight;
    e->xv.type = XR_TYPE_VIEW;
    e->xv.pose.orientation.w = 1;
    XrSwapchainCreateInfo ci = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
    ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    ci.sampleCount = 1; ci.width = (uint32_t)e->w; ci.height = (uint32_t)e->h;
    ci.faceCount = 1; ci.arraySize = 1; ci.mipCount = 1;
    if (failed(x, SDL_CreateGPUXRSwapchain(x->gpu, x->session, &ci, x->color_format, &x->swapchain[i], &x->images[i]), "SDL_CreateGPUXRSwapchain")) return -1;
    SDL_GPUTextureCreateInfo di = { 0 };
    di.type = SDL_GPU_TEXTURETYPE_2D; di.format = x->depth_format;
    di.width = (Uint32)e->w; di.height = (Uint32)e->h; di.layer_count_or_depth = 1; di.num_levels = 1;
    di.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    e->depth = SDL_CreateGPUTexture(x->gpu, &di);
    if (!e->depth) { SDL_Log("xr: depth buffer: %s", SDL_GetError()); return -1; }
    SDL_Log("xr: eye %d is %dx%d", i, e->w, e->h);
  }
  return 0;
}

/* ---------------------------------------------------------------- life cycle */

int xr_init(Xr *x) {
  memset(x, 0, sizeof *x);
  SDL_PropertiesID props = SDL_CreateProperties();
  SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
  SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_ENABLE_BOOLEAN, true);
  SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_INSTANCE_POINTER, &x->instance);
  SDL_SetPointerProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_SYSTEM_ID_POINTER, &x->system);
  SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_XR_APPLICATION_NAME_STRING, "FEZ");
  x->gpu = SDL_CreateGPUDeviceWithProperties(props);
  SDL_DestroyProperties(props);
  if (!x->gpu) { SDL_Log("xr: no GPU device with OpenXR: %s (is a VR runtime running?)", SDL_GetError()); return -1; }
  if (load_functions(x) != 0) return -1;

  XrSessionCreateInfo si = { XR_TYPE_SESSION_CREATE_INFO };
  if (failed(x, SDL_CreateGPUXRSession(x->gpu, &si, &x->session), "SDL_CreateGPUXRSession")) return -1;
  /* "local": the origin is where the head was when the session began, y up. Seated or standing, the scene is laid out
     around that spot. */
  XrReferenceSpaceCreateInfo ri = { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
  ri.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
  ri.poseInReferenceSpace.orientation.w = 1;
  if (failed(x, p_xrCreateReferenceSpace(x->session, &ri, &x->local), "xrCreateReferenceSpace")) return -1;
  return make_actions(x);
}

void xr_poll(Xr *x) {
  XrEventDataBuffer ev = { XR_TYPE_EVENT_DATA_BUFFER };
  while (p_xrPollEvent(x->instance, &ev) == XR_SUCCESS) {
    if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
      XrSessionState st = ((XrEventDataSessionStateChanged *)&ev)->state;
      x->focused = st == XR_SESSION_STATE_FOCUSED;
      if (st == XR_SESSION_STATE_READY) {                       /* the runtime is ready for frames: begin, and make the eyes' pictures once */
        XrSessionBeginInfo bi = { XR_TYPE_SESSION_BEGIN_INFO };
        bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        if (!failed(x, p_xrBeginSession(x->session, &bi), "xrBeginSession")) {
          x->running = 1;
          if (!x->neyes && make_swapchains(x) != 0) x->quit = 1;
        }
      } else if (st == XR_SESSION_STATE_STOPPING) {
        p_xrEndSession(x->session);
        x->running = 0;
      } else if (st == XR_SESSION_STATE_EXITING || st == XR_SESSION_STATE_LOSS_PENDING) x->quit = 1;
    } else if (ev.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) x->quit = 1;
    ev.type = XR_TYPE_EVENT_DATA_BUFFER;
  }
}

int xr_frame_begin(Xr *x) {
  x->drawing = 0;
  if (!x->running) return 0;
  /* 1) wait until the runtime wants the next frame; this paces the whole program to the headset's refresh */
  XrFrameWaitInfo wi = { XR_TYPE_FRAME_WAIT_INFO };
  x->frame.type = XR_TYPE_FRAME_STATE; x->frame.next = NULL;
  if (failed(x, p_xrWaitFrame(x->session, &wi, &x->frame), "xrWaitFrame")) return 0;
  XrFrameBeginInfo bi = { XR_TYPE_FRAME_BEGIN_INFO };
  if (failed(x, p_xrBeginFrame(x->session, &bi), "xrBeginFrame")) return 0;
  x->display_time = x->frame.predictedDisplayTime;
  read_hands(x);
  if (!x->frame.shouldRender) return 0;                          /* (xr_frame_end must still be called) */
  /* 2) where the eyes will be when the frame is seen */
  XrViewLocateInfo li = { XR_TYPE_VIEW_LOCATE_INFO };
  li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
  li.displayTime = x->frame.predictedDisplayTime;
  li.space = x->local;
  XrViewState vs = { XR_TYPE_VIEW_STATE };
  XrView views[XR_MAX_EYES];
  for (int i = 0; i < XR_MAX_EYES; i++) { memset(&views[i], 0, sizeof views[i]); views[i].type = XR_TYPE_VIEW; }
  uint32_t n = 0;
  if (failed(x, p_xrLocateViews(x->session, &li, &vs, XR_MAX_EYES, &n, views), "xrLocateViews") || (int)n != x->neyes) return 0;
  /* 3) take a picture from each eye's swapchain to draw into */
  for (int i = 0; i < x->neyes; i++) {
    XrEye *e = &x->eye[i];
    e->xv = views[i];
    XrPosef p = views[i].pose;
    Quat q = { p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w };
    e->view = mat_view(v3(p.position.x, p.position.y, p.position.z), q);
    e->proj = mat_projection(views[i].fov.angleLeft, views[i].fov.angleRight, views[i].fov.angleUp, views[i].fov.angleDown, 0.05f, 100.0f);
    XrSwapchainImageAcquireInfo ai = { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
    if (failed(x, p_xrAcquireSwapchainImage(x->swapchain[i], &ai, &x->image_index[i]), "xrAcquireSwapchainImage")) return 0;
    XrSwapchainImageWaitInfo wi2 = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
    wi2.timeout = XR_INFINITE_DURATION;
    p_xrWaitSwapchainImage(x->swapchain[i], &wi2);
    e->color = x->images[i][x->image_index[i]];
  }
  x->drawing = 1;
  return 1;
}

void xr_frame_end(Xr *x) {
  if (!x->running) return;
  XrCompositionLayerProjectionView pv[XR_MAX_EYES];
  XrCompositionLayerProjection layer = { XR_TYPE_COMPOSITION_LAYER_PROJECTION };
  const XrCompositionLayerBaseHeader *layers[1] = { (const XrCompositionLayerBaseHeader *)&layer };
  if (x->drawing) {                                              /* the pictures go back to the runtime (the drawing was submitted already) */
    for (int i = 0; i < x->neyes; i++) {
      XrSwapchainImageReleaseInfo ri = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
      p_xrReleaseSwapchainImage(x->swapchain[i], &ri);
      memset(&pv[i], 0, sizeof pv[i]);
      pv[i].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
      pv[i].pose = x->eye[i].xv.pose;
      pv[i].fov = x->eye[i].xv.fov;
      pv[i].subImage.swapchain = x->swapchain[i];
      pv[i].subImage.imageRect.extent.width = x->eye[i].w;
      pv[i].subImage.imageRect.extent.height = x->eye[i].h;
    }
    layer.space = x->local;
    layer.viewCount = (uint32_t)x->neyes;
    layer.views = pv;
  }
  XrFrameEndInfo ei = { XR_TYPE_FRAME_END_INFO };
  ei.displayTime = x->frame.predictedDisplayTime;
  ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
  ei.layerCount = x->drawing ? 1 : 0;
  ei.layers = layers;
  failed(x, p_xrEndFrame(x->session, &ei), "xrEndFrame");
  x->drawing = 0;
}

void xr_shutdown(Xr *x) {
  if (!x->gpu) return;
  SDL_WaitForGPUIdle(x->gpu);                                    /* nothing may be in flight when its textures go */
  for (int i = 0; i < x->neyes; i++) {
    if (x->eye[i].depth) SDL_ReleaseGPUTexture(x->gpu, x->eye[i].depth);
    if (x->swapchain[i]) SDL_DestroyGPUXRSwapchain(x->gpu, x->swapchain[i], x->images[i]);
  }
  for (int h = 0; h < 2; h++) if (x->hand_space[h]) p_xrDestroySpace(x->hand_space[h]);
  if (x->local) p_xrDestroySpace(x->local);
  if (x->session) p_xrDestroySession(x->session);
  SDL_DestroyGPUDevice(x->gpu);                                  /* this also ends the OpenXR instance */
  x->gpu = NULL;
}
