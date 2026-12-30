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

## The app in the Store

| | |
|---|---|
| Store ID | **9NQCCZ17FXKJ** |
| Page, once live | https://apps.microsoft.com/detail/9NQCCZ17FXKJ |
| Identity name | `10870thenail.Agentur` |
| Publisher | `CN=29C2969E-723A-4E87-9379-787C2F8BA50C` (thenail) |

[Package.appxmanifest](Package.appxmanifest) holds the identity from **Product management > Product identity** in [Partner Center](https://partner.microsoft.com/dashboard/products/9NQCCZ17FXKJ/overview); `python -I tools\store.py identity` compares the two. The website, with the privacy page the listing links to, is [site](../../site/README.md).

Anthropic's legal page asks a product that runs Claude Code to accept its Commercial Terms: they were accepted on 30 December 2026 with a Console account at https://platform.claude.com (agentur@nagel.se, organization nagel.se, no credits bought).

The address agentur@nagel.se, which the site, the listing and **Report this answer** use, is a Cloudflare Email Routing rule on nagel.se that forwards to the same inbox as kabelpost@nagel.se.

## Uploading

[tools/store.py](../../tools/store.py) is Kabelpost's: it talks to the Store's submission API with the Entra app that Partner Center trusts (credentials in the file `AGENTUR_STORE_ENV` names, by default the same as Kabelpost's; never printed). It takes `build\store\Agentur-store-*.msix`.

```powershell
python -I tools\store.py status
python -I tools\store.py draft             # first submission: fills the draft from listing.json, uploads; no commit
python -I tools\store.py update notes.txt  # later versions: packages replaced, release notes, committed
```

The age ratings, the generative-AI declaration and the `runFullTrust` reason are set in Partner Center only, so the first submission is finished and submitted there. A draft's upload URL runs out after a day or so: `store.py discard`, then `draft` again. The Store refuses a package whose version is not higher than the last.

### How the first submission went (30 December 2026)

`store.py draft` was of little use for it: until a submission is committed, Partner Center's website does not show what the API sent. The website showed no package, no listing text and no screenshots, and pricing (Free) and properties came through empty. What the website needed, in order:

1. **Pricing and availability**: base price USD 0.
2. **Properties**: *Developer tools > Utilities*; personal information yes, with the privacy URL; website and support; the **generative AI** declaration is a box here; "record and broadcast" unticked (games only).
3. **Age ratings**: *All other app types*; online content yes (AI-generated); violence, sexual content, language and drugs no; everything else no. Gives 3+ / PEGI 3 / ESRB Everyone. Saving accepts the IARC terms.
4. **Packages**: the `.msix` dragged into the page by hand (Claude in Chrome uploads at most 10 MB), Desktop ticked, Save. No `runFullTrust` reason was asked for anywhere, so it went into the notes for certification.
5. **Store listings**: **Import listings > Upload folder** with a folder laid out as Partner Center's own export is: `Agentur\listings.csv` (the export with the language columns filled from [listing.json](listing.json)) and `Agentur\<language>\chat-light.png`, `chat-dark.png`. The screenshot paths in the .csv must start with the picked folder's name (`Agentur/sv/chat-light.png`), or the import fails with "We couldn't process this .csv file" and no errors listed. The folder must be picked in Chrome's own dialog; a script-driven upload fails the same way. FileSize's `tools/store/Make-ListingImport.py` does the filling.
6. **Additional Testing Information** (left menu): the notes for certification, by hand.

Then **Submit for certification**.

## The submission

- **Pricing and availability**: Free.
- **Properties**: category *Developer tools*. Privacy policy `https://agentur.nagel.se/privacy`, website `https://agentur.nagel.se/`, support `agentur@nagel.se`.
- **Generative AI** (Store policy 11.16): yes. The answers are written by the agent the user has chosen, with that agent's own service. Every answer has *Report this answer* in its right-click menu, which writes an email to the developer for the user to read and send.
- **Dependencies on other software**: Agentur needs Claude Code, GitHub Copilot CLI or OpenCode. Claude Code and Copilot CLI need an account with their service; OpenCode has free models of its own and needs none. The description says so, and the app says what is missing and helps to install it.
- **Age ratings**: the questionnaire. There are no purchases, and users do not meet each other. The answers come from an AI service.
- **`runFullTrust`**: *Agentur is a desktop app built with WinUI 3 and Win32. It keeps a tray process that starts the agents' command-line programs in the folders the user has chosen, talks to them over stdin and stdout, and measures what they use of the PC, which need a full-trust process.*
- **Notes for certification**: in [listing.json](listing.json). With OpenCode the tester sees an answer without an account; Claude Code and Copilot CLI need one.
- **Packages**: the x64 `.msix` only, by choice: ARM64 PCs run it emulated.

## Listing

[listing.json](listing.json) has the text in all 19 languages the app speaks: what every language shares at the top, and under `listings` each language's short description, description, features, search terms, release notes and picture captions. `tools\store.py draft` sends every language there, each with its own screenshots or the English ones.

The names Claude Code, GitHub Copilot, OpenCode, Anthropic and GitHub are used only to say what Agentur works with. Their logos are not used, and the text says that Agentur is not affiliated with them.

## Screenshots

Agentur with invented projects, in `Screenshots\<language>\chat-light.png` and `chat-dark.png`, taken by [tools/store-screenshots.py](../../tools/store-screenshots.py):

```powershell
python tools\store-screenshots.py            # every language, light and dark
python tools\store-screenshots.py sv de      # some of them
```

It runs the real Claude Code against a pretend model, off the screen: no account is used, and the desktop is left alone. What is said in the pictures is in English in every language.
