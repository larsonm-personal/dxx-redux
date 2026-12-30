# android build dependencies

The Android app is branded **DXX-Revival**. Play publishing uses `com.dxxrevival.app`;
Redux development/GitHub package IDs, namespaces, native library names and save
directories are retained for upstream merges.

- see auto-download scripts in `android/get_deps/`
- for a fresh Ubuntu VM, see `android/get_deps/README-ubuntu.md`
- create `dependency_base.txt` in the repo root with the path to your dependency directory (e.g. `C:\local`)
- android NDK (gets automatically found under `<dependency_base>/android-ndk.../`)
- android SDK command line tools (`<dependency_base>/android-sdk.../`)
- JDK (`<dependency_base>/jdk.../`)
- wsl (for bash)

# Host JVM tests without an Android SDK

With JDK 21 installed, generate the pinned wrapper once and run the existing
pure JVM test tasks from the repository root:

```bash
bash android/get_deps/helpers/get_gradle_wrapper.sh
bash android/gradlew -p android -PhostJvmOnly=true \
  :mission-metadata-core:test :proxy-tests:test --console=plain --no-daemon
```

`hostJvmOnly` selects the existing metadata core, metadata CLI and proxy modules,
without configuring `:app`, resolving Android plugins, or generating
`local.properties`. Production sources, dependency versions and test definitions
remain in their original module builds. The proxy tests need local UDP sockets;
the historical comparison remains opt-in with `-PcompareProxyHistory=true`.

This mode does not run `:app:testDebugUnitTest` or Android instrumentation tests.
For the app unit tests, omit `-PhostJvmOnly=true` and use the normal Android SDK
setup. Neither host suite establishes Android lifecycle, JNI or device parity.

# Sharing game data between worktrees

For the PowerShell device tests, set `DXX_TEST_GAME_DATA_ROOT` to the absolute
path of an existing `game_data` directory containing `game_data_index.txt`.
The runner looks up files there and leaves both checkouts' indexes alone.
Shareware tests verify the pinned files under `shareware/d1` and `shareware/d2`
in the same directory unless given an explicit fixture path. If a required
file is missing, update the source directory and its index before rerunning
the test. Unset the variable to use the current checkout's normal indexing
and extraction.

# VS code extensions

- extension pack for java (ms)

# google play console setup

Run `./android/0_upload_to_test.ps1` for the publishing menu:

1. Build and upload to Play Store (default; Internal build, internal track)
2. Build and release both Android APKs on GitHub
3. Do both, with Play Store first and GitHub second
4. Build Release and upload to closed testing (alpha)

For each closed testing release, run:

```powershell
./android/0_upload_to_test.ps1 -Action 4
```

Option 4 uses Release signing and the existing `alpha` closed track. For a custom
closed track, create it in Play Console first and pass `-Action 4 -TrackName NAME`.
Use `-Action 4 -BuildOnly` to build locally without authentication or upload.
The upload path queries all tracks and uploaded bundles before building to avoid
reusing a version code from internal testing or a draft. Revision 9 requires a new
commit; a checkout older than the uploaded commit count is rejected.

One-time setup in Play Console: complete the store listing (including screenshots
from the store asset pipeline), app content declarations, privacy policy, pricing
and country availability. Under Testing > Closed testing > Alpha, configure the
tester email list or Google Group and retain the opt-in link for testers. Keep
`play-store-credentials.json`, `keystore.properties` and the upload keystore private.

See [Local credentials](CREDENTIALS.md) for the short signing and OAuth setup checklist.

After upload, check Publishing overview and the Alpha release. The script requests
a completed release; Google review or managed publishing may still delay tester
availability. If Google requires `changesNotSentForReview`, the script reports that
you must send changes for review in Console. A release left in draft makes the
wrapper fail (the deploy helper exits with code 2) and requires completing setup
and starting the rollout in Console. A
successful API commit alone does not establish that testers can install it.

Options 2 and 3 ask for the GitHub release version before work starts. Use
`-Action 3 -ReleaseVersion 1.2.0 -BuildMode Unclean` to run both without prompts. `-BuildOnly` builds
the selected destinations locally; existing `-BuildType`, `-TrackName` and
`-BuildOnly` invocations keep the Play Store path unless `-Action` is supplied.
GitHub publishing requires clean, pushed app source; Markdown documentation and release-helper edits are allowed.

GitHub builds ask **clean or unclean** once, before either destination starts.
Enter selects unclean (incremental). `-BuildMode Clean` rebuilds the app without
compiled task cache reuse; `-BuildMode Unclean` preserves outputs and enables
Gradle's build cache, Kotlin incremental compilation, daemon reuse and parallel
project execution. `-BuildMode` also works with `release-github.ps1` directly.
Current and legacy editions retain separate outputs under `app/build/github`
and `app/build/legacy`, with task history in `.gradle/release-github` and
`.gradle/release-legacy`. Downloaded dependencies and the Gradle build cache stay
shared. The first build populates these directories; later builds
reuse unchanged work. Clean/unclean describes build outputs, not Git source status.
Both modes verify the APK's signing, package, versions, SDKs and packaged Kotlin
and native build identity before accepting it. `-UploadOnly` never asks or builds.
Configuration caching is disabled while custom tasks depend on execution-time
Project access. Dependency verification and native compiler input checks stay enabled.

Run `./android/1_build_aab_apk.ps1 -BuildType 2` to build a release AAB and a
signed universal direct-install APK together. Release/Internal build the Play
AAB (`com.dxxrevival.app`), then the GitHub APK (`com.dxxredux.app.github`), reusing
native compilation. Both files appear in `android/build-outputs/` with a
matching timestamp/version name; the APK ends in `-universal.apk` and contains
all three supported ABIs. Release and Internal (`-BuildType 3`) require
`android/keystore.properties`; Debug (`-BuildType 1`) uses the debug signing key.
`-OutputPath` overrides the AAB destination and puts the matching APK beside it.

The Release/Internal APK can coexist with a Play installation, with separate app
data. Keep using the same `keystore.properties` and keystore for direct APK
updates. Android rejects an update with the same package ID but a different
signing certificate; Play's app signing key differs from the local upload key.
Older combined release APKs used the Play package ID and could conflict for this
reason. Install the new direct APK alongside the old app; export/import your
configuration if needed, and keep the older installation to retain its saves. Debug
uses the Play package ID (`com.dxxrevival.app`) and debug key, so use an emulator
or dedicated test device for those APKs. Direct Gradle development builds retain
`com.dxxredux.app` unless `-PplayApplicationId=com.dxxrevival.app` is supplied;
the publishing scripts always supply it.

Check a Release/Internal pair without installing it:
`./android/tests/test_combined_package_identity.ps1 -Aab PATH -Apk PATH`.

For direct APK downloads without Play Store installation, see the usage and setup comments in [release-github.ps1](release-github.ps1).

Three distributions share the same launcher UI and native engines:

| Distribution    | Minimum Android | Gradle selection                         | Application ID                   |
| --------------- | --------------- | ---------------------------------------- | -------------------------------- |
| Google Play     | API 24 (7.0)    | `-PplayApplicationId=com.dxxrevival.app` | `com.dxxrevival.app`             |
| GitHub matching | API 24 (7.0)    | `-PgithubRelease=true`                   | `com.dxxredux.app.github`        |
| GitHub legacy   | API 23 (6.0)    | `-PlegacyRelease=true`                   | `com.dxxredux.app.github.legacy` |

All three target API 36 (Android 16). Both GitHub distributions exclude Google
Play Games and Play update runtime SDKs. Separate application IDs allow them to
coexist; each installation has its own app data.

Edit `android/distribution_versions.conf` to change the current or legacy
minimum/target SDK pair. Gradle, About, diagnostic headers and release checks
use that file; dependency/tool pins remain in `get_deps/tool_versions.conf`.

On Android 6, the legacy APK requests VM safe mode to avoid an observed old ART
compiler crash in Kotlin coroutine code. This can slow the launcher and other
Java/Kotlin work; the native game engines remain compiled. Android 7 and newer
use normal VM compilation, including when running the legacy APK.

Build/publish both APKs in one `android-vVERSION` release with
`./android/release-github.ps1 -Version 1.2.0`. Add `-BuildOnly` to prepare both
builds locally, or `-UploadOnly` to verify and publish both saved builds without
rebuilding. `-Legacy -BuildOnly` prepares only the legacy APK locally.
Public filenames start with `dxx-revival-VERSION-` and use
`android-1-recommended-universal.apk` for Android 7.0 or
newer and `android-2-only-for-android-6.0-universal.apk` for the legacy APK, after
the shared product/version prefix. The numbers sort the recommended download
first. Use the legacy APK only on devices unable to install the recommended APK.
Generated notes include each APK's inspected minimum/target SDK and SHA-256.
Both builds must have the same source commit, versionCode and signing certificate.

Only the two signed universal APKs are uploaded. Build metadata and checksums stay
in the local output directory for `-UploadOnly` verification. Reusing a version
rebuilds both APKs, moves the tag to the built commit, refreshes generated notes
and removes obsolete metadata/checksum attachments. Custom notes and the
release's draft/published status are preserved. Once both uploaded APK hashes
are verified, the helper retires an old separate legacy release/tag for that
version. A draft keeps the previous legacy release until publication.
GitHub automatically adds the source ZIP/tarball links; these cannot be disabled
or deleted as release assets.

Run `./android/tests/test_android_distributions.ps1` to build and inspect all
three debug APKs, including both native engines for every supported ABI. To
run existing device tests against a direct-install APK, set `DXX_TEST_PACKAGE`
to its application ID and `ANDROID_SERIAL` to the device serial first.
`tests/test_distribution_build_info.ps1 -Serial SERIAL -Apk APK` checks the
installed About text and log header against that APK's actual identity/SDKs.
`tests/test_xcrash_native_report.ps1 -NoBuild -Serial SERIAL` verifies a native
crash and its distribution/version/date/SDK header on an emulator.
Use `helpers/run_test.ps1 -ScriptName test_distribution_launch.jsonc` for the
short D1/D2 gameplay/automap check after setting the package/device variables.

## basic, and programmatic access

- https://support.google.com/googleplay/android-developer/answer/6112435
- note on programmatic auth https://stackoverflow.com/questions/76541480/how-does-fully-create-an-internal-release-on-google-play-console-via-api

## Google matchmaking identity and optional Play Games

Production online matchmaking requires ordinary Sign in with Google, not a Play
Games profile. Interactive login follows an explicit Connect/online-resume action;
automatic reconnect uses an origin-scoped server session and never opens sign-in UI.
Play and GitHub builds support Google sign-in; CI builds remain provider-free and LAN-only.
Installation keys and
proof-of-work are retained only for debug clients connecting to literal loopback
addresses or the Android emulator host alias, with development authentication
explicitly enabled on the loopback server. They cannot authenticate to production.

Set `matchmaking_google_client_id` in the ignored `auth_config.jsonc` to a web
OAuth client ID. Register Android OAuth clients for the application ID and actual
signing certificate (including Play app signing, debug and supported distribution
signatures as appropriate). Set the same audience as `GOOGLE_CLIENT_ID` on the server,
and set `GOOGLE_AUTH_ORIGIN` to its public HTTPS origin. The reverse proxy must route
both `/ws` and `/api/v1/auth/*` to the WebSocket listener. Do not forward credentials
through redirects or deploy a mismatched pre-protocol-9 client/server pair.

The configuration loader accepts only `matchmaking_google_client_id` and
`games_app_id`, both strings. Missing values and the shipped template leave the
corresponding provider unconfigured. Obsolete `server_client_id`/secret fields,
unknown fields and malformed values fail the build instead of enabling a fallback.
The actual loader's regression tests run with `:app:testAuthenticationConfig`
and are included in `tests/test_gradle_unit_tests.ps1`.

Play Games is independent, default-off groundwork for future achievements. Its
`games_app_id` configuration does not enable it. `PlayGamesFeatures` exposes explicit
enable/disable, noninteractive refresh, and separate availability/consent/profile
readiness. No achievements button or achievement synchronization is implemented yet.
Startup does not initialize its SDK; consent is excluded from backup/transfer.
Disabling our integration invalidates pending results, but does not sign out the
platform account or unload an already initialized SDK. A PGS profile may belong to
a different Google account; future progress uploads must retain explicit profile
attribution and must never reset matchmaking bans or resource budgets.

### Real-provider qualification still required

Ordinary builds currently expose LAN multiplayer only. For an explicitly opted-in
online qualification APK, build with `-PonlineMatchmaking=true` (for GitHub, also
use `-PgithubRelease=true -PisolatedGithubBuild=true`). This makes the launcher
Multiplayer button open the server browser; it does not initiate Google sign-in.
Select a callsign, enter `wss://HOST/ws`, and choose Connect to begin sign-in.

Use an owned Google-enabled device and a build whose application ID and signing
certificate are registered in the same OAuth project as the configured web client
ID. Supply the matching audience and public HTTPS origin on an owned test server.
Do not put OAuth tokens, login challenges or server session credentials in reports.

- With a Google account that has no Play Games profile, cold-launch the app, browse
  multiplayer, play single-player and use LAN without a Google/PGS prompt
- Choose Connect explicitly; verify Google account selection precedes the gameplay
  connection and does not request creation of a PGS profile
- Cancel the prompt, retry, rotate or close the activity during sign-in, and switch
  server/account; only the current action may establish a session
- Interrupt the control connection after successful login; reconnect must use its
  existing server credential or ask the user to choose Connect, never open provider UI
- Verify room join, friend join and a relayed game with PGS disabled; an account ban
  must still reject login and close an existing session

The optional PGS boundary currently has no shipping feature button. Before wiring
achievements UI, qualify its explicit enable/disable and profile-switch behavior
on device, including a process restart after opt-out. Host tests and manifest
inspection alone do not establish the behavior of an initialized Google SDK.

See [Google sign-in](https://developer.android.com/identity/sign-in/credential-manager-siwg-implementation)
and [PGS platform identity guidance](https://developer.android.com/games/pgs/platform-authentication).

## crash reports

- Open the launcher's Settings gear, then Advanced, to export crash reports
- If xCrash only shows the child exit stub or another incomplete native report, inspect the exported tombstone's `dxx-redux breadcrumbs` section before digging into gameplay logs
- If the tombstone is missing custom sections or the crash callback only had emergency data, also inspect any exported `crash_error_*.txt` fallback report from the same Advanced page export

## code quality

See [CODE_QUALITY.md](CODE_QUALITY.md) for the mixed-language check/fix runner, installation, preview and scoped reruns. Its default scope excludes inherited upstream files and all of `d1/` and `d2/`.
