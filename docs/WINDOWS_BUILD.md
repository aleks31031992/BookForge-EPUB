# Windows x64 build

The repository builds a Windows installer on GitHub Actions. No compiler, Qt SDK, or CMake installation is needed on the user's computer.

1. Open the repository's **Actions** tab.
2. Select **Windows x64 installer**.
3. Choose **Run workflow** to request a build, or open the run started by a source update or pull request.
4. When it finishes, download **BookForge-EPUB-Windows-x64-Setup** from the run's **Artifacts** section.
5. Unzip the downloaded artifact and run `BookForge-EPUB-Setup-x64.exe`.

The workflow installs Qt WebEngine, builds the x64 executable, runs the visual-editor EPUB round-trip smoke test, and bundles the WebEngine runtime before packaging. If the test fails, no new installer should be uploaded.

Artifacts are retained for 14 days. They are CI builds of the current development editor, not stable product releases. The workflow currently targets Windows x64 only; a Linux build and signed/public release installers are not configured.
