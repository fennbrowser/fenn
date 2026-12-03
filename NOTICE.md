# Notice

Fenn is a web browser based on Mozilla Firefox. It is built from Firefox's
source code with the changes in this repository applied.

Fenn is not made, endorsed or supported by Mozilla. Mozilla and Firefox are
trademarks of the Mozilla Foundation; Fenn does not use the Firefox name or logo
as its own.

## Licensing

- The Firefox source code, and the patches in `patches/` that modify it, are
  licensed under the Mozilla Public License 2.0 (MPL-2.0). Firefox also includes
  third-party components under their own licenses; see `toolkit/content/license.html`
  in the Firefox source tree, shown as `about:license` in the browser.
- This project's own code (the native WinUI pane and shell core, scripts,
  branding files, configuration and tests) is licensed under the Mozilla Public
  License 2.0. See [LICENSE](LICENSE).
- Documentation is licensed under Creative Commons Attribution 4.0 International
  (CC BY 4.0). Code examples in the documentation are licensed under the
  Mozilla Public License 2.0 (MPL-2.0).
- The Windows App SDK that the native code builds against is Microsoft's, under
  its own license terms.
- The blocked camera, microphone, notification and location artwork comes from
  Microsoft Fluent System Icons, copyright 2020 Microsoft Corporation. The MIT
  license accompanies the paths in [FluentSystemIcons-LICENSE.txt](native/WinUIPane/FluentSystemIcons-LICENSE.txt).
