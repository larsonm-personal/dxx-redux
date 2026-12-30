# Cleanup and readability, second pass

Continue in the linked checkout of `cleanup/readability` based on
`fd2d79e85`. Keep the first pass intact as a separate review point. The
original `cmake` checkout stays clean. Leave Git commits and publication
to the maintainer.

1. Recheck the first pass, then look for repeated production code outside
   it. Prioritize cases where copies have diverged or the same rule has
   several owners. Avoid combining superficially similar code that needs
   different policies.
2. Review the launcher, audio previews, mission metadata, save handling,
   shared game code, XL integration, supporting tools and tests. Follow
   the existing platform boundaries. Keep D1 and D2 changes small and
   check both games when a shared rule changes.
3. Reproduce concrete behavior problems in the existing test suites and
   keep regression coverage with the fixes. Prefer common helpers at the
   level of a real operation over new layers or broad style changes.
4. Run the scoped project formatter, builds and relevant host, JVM and
   device checks. Record results, gaps and file decisions in the review.
   Verify a patch relative to the first pass and a complete patch against
   the original base, including untracked source files.

## Native asset cleanup

Debug compatibility runs reported frees of empty PCX rows in both games.
D2 also kept old counts across model and bitmap registry replacement.
Keep these fixes with their native owners. Use the existing model teardown
for HAM reloads, count only the extra exit textures actually loaded, and
unwind a partial load before the next level. The D1 bitmap bank, wall
replacements and exit texture fallback in D2 can use one PIG directory
reader. Preserve separate policies for full generations and individual
textures. Exercise the paths in the existing desktop compatibility suite
and make its debug allocator warnings fail the test.

## Menus and display

The pilot selection screen lost the next stick movement if the player
released the stick in a dialog above it. Record the previous value when
SDL delivers an axis event in each engine. Share the edge and shortcut
rules between menus and list boxes. Exercise changes of direction, held
sticks and returning from a prompt. Keep the pilot file reader and writer
in each game's playsave.c and check the generated section boundaries by
reading the file back.

Keep each game's HUD queue and draw order. Move this fork's repeated row
measurement, co-op progress layout and rectangle queries into one shared
module. Check centered text, overlap, boss health and the available rows
in each game. Keep GPU query state with the Android timer and exercise
nested views, late results and context loss.

## Import and launcher

Give Start Game and Accept Join one gesture implementation. Cancel a
press if the player changes before release. Check this with real touch
events on the disposable test device. Share the import notices, archive
progress display, missing archive details and mission contents summary.

Keep LZMA properties and decoder calls together in the installer reader.
A whole chunk has to finish cleanly. A streamed entry can stop once its
range has been delivered. Check both codecs with small fixtures, a large
cancellation case and available local installers. Keep catalog discovery
with the PowerShell runners and verify the Bash helper on a running game.

## Custom audio

Keep Android document reads and archive imports outside the music picker.
Prepare the tracks in a separate directory for each source and publish
only completed tracks together with the catalog. Recheck the selected set
after fingerprinting. Exercise interrupted imports, two managers editing
the same catalog and rollback when a later file cannot be published.

Select device checks with one dispatch on the requested suite. Retain
the existing runner options and success messages and let an unknown
suite fail visibly. Test both seekable documents and a streamed archive
through the debug provider using an isolated music catalog.

## Local test inputs

Let linked checkouts share original media without copying the game data.
The JVM tests accept an absolute path with `-PtestGameDataRoot=<path>`.
The standalone extraction tests accept `-DDXX_TEST_GAME_DATA_ROOT=<path>`
when configuring CMake. Both default to this checkout's `game_data`.
Use test-owned directories for generated profiles and mission imports.
Repeat the configuration tests in parallel in both desktop builds.

Use JUnit temporary directories for archive, file-copy and catalog tests.
Give the Windows developer probe long-path support for the two hashes
in a published mission path. Check that the publisher creates the
descriptor and that the probe finds all seven original texture samples.

Keep offline builds offline on a dependency cache miss. Exercise the
cache hit and miss with a local fixture. Wait for the formatter test's
children before removing their directories.

Share file handling and sample state across the input demo tests. Keep
the recorder's extra autoselect setting explicit and preserve the checks
for both games. In route tests, set a wall and its reverse lookup together
and derive trigger links from the walls that each test places.

Run both interactive emulator launchers through one provisioning helper.
Check a normal install, skipping game data, and failures on the first
device. The tests use simulated device calls and verify which emulators
belong to the launcher.

Share CMake setup for source archives built by the project. Verify that
requesting a source tree twice leaves its own build scripts inactive.
Compare CMake 3.22 and 3.31 with local fixtures, then recheck the native
compile commands and extraction tests.

Run the launcher and runner checks under Windows PowerShell 5.1 and
PowerShell 7. Retain the child process handle while it is alive. Both
runners must recognize missing results, explicit skips and nonzero exits
consistently. Check the recorded outcome and skip reason as well.
Both runners should preserve empty arguments, spaces, embedded quotes
and a final backslash. Use the existing argument quoting helper.
