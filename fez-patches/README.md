# Patches to FEZ, while we experiment

FEZ is Jon's (github.com/jonphilpott/fez), and fez-xr builds it as it is. Sometimes an experiment here needs something
FEZ does not have yet: usually a public function for something an app can only do by reaching into `FezSynth`. Rather
than wait, or copy FEZ's code into fez-xr, the change is written as a patch to FEZ and kept here. `flake.nix` applies
every `*.patch` in this directory, in name order, before it builds FEZ and runs FEZ's own tests. The FEZ it builds then
calls itself `0.6.0+1` with one patch on FEZ 0.6.0, `0.6.0+2` with two, so a patched build is never mistaken for Jon's.

These are on their way to Jon, not a fork. Each one:

- is one change, written the way FEZ is written (its style, its comments, a test in its `test/`), so that it can go to
  Jon as a pull request unchanged;
- says in its commit message what fez-xr wants it for;
- goes to Jon once the experiment shows it is worth having, and is deleted from here once his FEZ has it (or once we
  stop needing it). If Jon would rather it were done another way, fez-xr follows his way.

## Making one

Against a checkout of Jon's FEZ at the commit `flake.lock` pins:

    git commit                                   # the change, with FEZ's tests passing (make test)
    git format-patch -1 --zero-commit --no-signature -o ../fez-xr/fez-patches --start-number N

then rename it `NNNN-short-name.patch` and `git add` it here (the flake sees only what git tracks).

After `nix flake update fez-src`, a patch that Jon has taken in will no longer apply; delete it. One that fails
for another reason needs remaking against the new FEZ.

Building against a local FEZ with `--override-input fez-src path:../fez` applies these patches too, so that checkout
should be Jon's FEZ without them.

## The patches

| Patch | What it adds | Wanted for | Sent to Jon |
| --- | --- | --- | --- |
| 0001-fez_remove_route | `fez_remove_route(s, i)`: take route i out of the modulation matrix | a spatial modulation matrix | not yet |
| 0002-make-lib | `make lib` and `make install-lib`: libfez.a, the headers and fez.pc | building fez-xr against FEZ (the flake used to do it itself) | not yet |
| 0003-fez_set_route-public | `fez_set_route` moved from FEZ's internals to the public calls, with a comment (made on top of 0001: they touch the same lines of fez.h) | the patch rack adding routes and setting weights | not yet |
