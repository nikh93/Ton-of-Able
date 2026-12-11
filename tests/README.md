# Tests

One JUCE console program, `JamFoundryTests` (CMake target of the same name, also registered
with CTest). `TestMain.cpp` runs every `juce::UnitTest`; the `*Tests.cpp` files are grouped by
topic, the `*Checks.h` files are included by them.

The tests use no audio device and make no timing assertions. Fixtures are written to the
system's temporary directory and removed afterwards; bundled models and samples are read from
`resources/` (`JAMFOUNDRY_RESOURCES_DIR`).

`DriveAudition.cpp` and `RockAudition.cpp` are not tests: they build the targets of the same
name, which render WAV files for listening.
