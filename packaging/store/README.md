# Microsoft Store

The Store package is an MSIX of the same build the installer and the zip take. `build.ps1 -Store` copies the files into `build\store\layout\<platform>`, adds [Package.appxmanifest](Package.appxmanifest) (as `AppxManifest.xml`) and the logos in [Images](Images) (drawn by `tools\store-images.ps1`), and packs them:

```powershell
.\build.ps1 -Platform x64 -Store
.\build.ps1 -Platform ARM64 -Store
```

They are unsigned: the Store signs what it publishes.

Packaged, the app does some things differently, decided at run time:

- **Start with Windows** is the manifest's `StartupTask`, off until the user turns it on.
- **Agents and terminals** are started outside the package, so that what they install or write under `AppData` is where other programs see it.
- **Notifications** use the package's own identity.

## Before the first submission

1. Reserve the name **Agentur** in [Partner Center](https://partner.microsoft.com/dashboard/apps-and-games/overview). The `Identity Name` in [Package.appxmanifest](Package.appxmanifest) is a guess until then: take the real one from **Product management > Product identity**.
2. Get an answer from Anthropic on its terms.
3. Put the website in place ([site](../../site/README.md)): the listing links to its privacy page. Create the address agentur@nagel.se, which the site, the listing and **Report this answer** use.

## The submission

- **Pricing and availability**: Free.
- **Properties**: category *Developer tools*. Privacy policy `https://agentur.nagel.se/privacy`, website `https://agentur.nagel.se/`, support `agentur@nagel.se`.
- **Generative AI** (Store policy 11.16): yes. The answers are written by the agent the user has chosen, with that agent's own service. Every answer has *Report this answer* in its right-click menu, which writes an email to the developer for the user to read and send.
- **Dependencies on other software**: Agentur needs Claude Code or GitHub Copilot CLI, and an account with one of them. The description says so, and the app says what is missing and helps to install it.
- **Age ratings**: the questionnaire. There are no purchases, and users do not meet each other. The answers come from an AI service.
- **`runFullTrust`**: *Agentur is a desktop app built with WinUI 3 and Win32. It keeps a tray process that starts the agents' command-line programs in the folders the user has chosen, talks to them over stdin and stdout, and measures what they use of the PC, which need a full-trust process.*
- **Notes for certification**: in [listing.json](listing.json). The tester needs an account with Claude or GitHub Copilot to see an answer.
- **Packages**: both `.msix` files.

## Listing

[listing.json](listing.json) has the text in all 19 languages the app speaks: what every language shares at the top, and under `listings` each language's short description, description, features, search terms, release notes and picture captions. It has the same form as Kabelpost's, whose `tools\store.py` can send it.

The names Claude Code, GitHub Copilot, Anthropic and GitHub are used only to say what Agentur works with. Their logos are not used, and the text says that Agentur is not affiliated with them.

## Screenshots

Agentur with invented projects, in `Screenshots\<language>\chat-light.png` and `chat-dark.png`, taken by [tools/store-screenshots.py](../../tools/store-screenshots.py):

```powershell
python tools\store-screenshots.py            # every language, light and dark
python tools\store-screenshots.py sv de      # some of them
```

It runs the real Claude Code against a pretend model, off the screen: no account is used, and the desktop is left alone. What is said in the pictures is in English in every language.
