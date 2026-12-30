# TestFlight and App Store

[AUv3 TestFlight and App Store](../.github/workflows/apple-auv3-release.yml)
builds the container app and its embedded instrument on a fresh GitHub-hosted
Mac. It runs only when dispatched manually on `main`. Desktop releases and
the self-hosted simulator checks have no access to its signing credentials.

## Prepare the Apple account

1. Register explicit App IDs for the app and extension. The default pair is
   `io.github.yasuyuki-baba.Synth1X` and
   `io.github.yasuyuki-baba.Synth1X.AUv3`. For a different app ID,
   keep the `.AUv3` suffix on the extension. Enable the same
   `group.<app-bundle-id>` App Group on both iOS IDs. The default is
   `group.io.github.yasuyuki-baba.Synth1X`. Enable
   [Inter-App Audio](https://developer.apple.com/documentation/bundleresources/entitlements/inter-app-audio)
   on the iOS container app ID so the app can open the audio unit on a device.
   Only the device app requests `inter-app-audio`. The AUv3 extension and
   simulator builds omit it.
2. Create the **Synth1X** app record in App Store Connect. Use the same app ID and add
   both platforms for universal purchase. Record the numeric Apple ID from
   App Information.
3. Create two [App Store Connect provisioning profiles](https://developer.apple.com/help/account/provisioning-profiles/create-an-app-store-provisioning-profile/)
   per platform, one per bundle. Select the Apple Distribution certificate
   that will sign the build. Regenerate affected iOS profiles after changing
   App Groups or Inter-App Audio and update the corresponding GitHub secrets.
   The iOS app profile must allow `inter-app-audio` before signing.
4. Export the distribution certificate and its private key as a password-protected
   PKCS#12 file. For macOS include the Mac Installer Distribution certificate
   and its private key in the same file. The Developer ID identities used for
   the desktop DMG serve a different distribution channel.
5. For uploads, create an [App Store Connect team API key](https://developer.apple.com/documentation/appstoreconnectapi/creating-api-keys-for-app-store-connect-api)
   with permission to upload builds. Record its key ID and issuer ID.

## Configure GitHub

In **Settings → Environments**, create `apple-store-ios` and
`apple-store-macos`. For each environment, choose **Selected branches and tags**
and allow only the **branch** `main` before adding secrets. Configure
reviewer approval if desired. Keep signing material out of repository-wide
secrets, workflow inputs and source control.

| Environment variable | Value |
| --- | --- |
| `APPLE_TEAM_ID` | Ten-character Apple Developer team ID |
| `SYNTH1X_APP_ID` | App bundle ID, normally `io.github.yasuyuki-baba.Synth1X` |
| `ASC_APP_ID` | Numeric Apple ID of the app for uploads |
| `ASC_KEY_ID` | App Store Connect team API key ID for uploads |
| `ASC_ISSUER_ID` | API key issuer UUID for uploads |

| Environment secret | Value |
| --- | --- |
| `STORE_P12_BASE64` | Base64 of the platform's distribution PKCS#12 file |
| `STORE_P12_PASSWORD` | Password for that file, in plain text inside the secret |
| `APP_PROFILE_BASE64` | Base64 of the platform's application profile |
| `UNIT_PROFILE_BASE64` | Base64 of the platform's AUv3 extension profile |
| `ASC_KEY_BASE64` | Base64 of the complete API key `.p8` file, for uploads only |

On a Mac, pipe each file directly into GitHub CLI to avoid printing the
encoded contents. For example, after creating the environments, run

```sh
base64 < App.mobileprovision | gh secret set APP_PROFILE_BASE64 --env apple-store-ios
base64 < Unit.provisionprofile | gh secret set UNIT_PROFILE_BASE64 --env apple-store-macos
```

## Run a build

1. Check the [unsigned archives and simulator results](apple-auv3.md) for
   the reviewed source. Open **Actions → AUv3 TestFlight and App Store →
   Run workflow**. Select `main` and `ios`, `macos` or `both`.
2. For a release build, enter the same existing stable **release tag** as
   the desktop release, such as `v1.0.0`. Leave **version** empty. The
   workflow verifies the tag is in `main` history, uses the tag's exact
   commit and derives the marketing version from it. It creates no tags.
   For an untagged signing check, leave **release_tag** empty, enter a
   numeric **version** and choose **export**. This uses the dispatch commit.
3. Enter a new build number from 1 to 9999, increasing it for each upload,
   including across macOS version changes. Start with **export**. This signs
   both targets, checks the archive's identities, versions and entitlements,
   and exports an IPA or signed PKG without an API key. The temporary
   keychain and profiles are removed; the packages stay on the runner.
4. When ready, manually run **upload** with the same release tag.
   Untagged uploads are rejected. This repeats the archive and package
   checks before sending to Apple. If one platform succeeds, retry only
   the missing platform. Check App Store Connect before retrying an
   interrupted upload.
5. Wait for Apple processing and resolve any export compliance questions.
   Choose the build for TestFlight testing. For a public release select the
   tested build in the App Store version and submit it for review separately.
   The workflow never adds testers, submits for review or publishes the app.

For an untagged internal beta, use Xcode's **TestFlight Internal Only**
distribution option. This path does not use the release workflow above
and does not require a desktop tag.

Before distribution, verify the app icon and metadata, privacy declarations
and required-reason API usage, [licensing](publication/README.md), signed
device behavior and real DAW hosting. A successful local export cannot
establish App Store acceptance.

## Verify macOS library access

The signed macOS AUv3 extension needs read/write access to user-selected
files and permission to create app-scoped bookmarks. The export check
verifies both entitlements on the extension. The extension stores the
bookmark in its own settings directory and retains access while the
instrument is loaded, including when its editor is closed.

In a signed build, use **Add… → Choose library folder…** to select a folder
outside the sandbox. Save a patch, quit the host and reopen it. Verify
that the patch loads and that another save succeeds without a new prompt.
Add a URL sound, quit the host and extension, then rename the library folder
in Finder. Reopen the host and check that **Refresh** still updates that
sound and **Save** still offers **Save as...**. The extension uses the path
in the saved bookmark to move the link list when macOS resolves the folder
at its new location. An existing list at the destination must remain intact.
If the folder becomes inaccessible or a previous build only stored its
path, select the folder again to grant access.
