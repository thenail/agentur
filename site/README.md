# agentur.nagel.se

Agentur's website: a start page, the privacy statement and the terms of use, in English and Swedish.
Static HTML built from `content/<lang>/*.html` by `build.mjs`, to be served by a Cloudflare Worker
(`src/worker.js`) in the same way as kabelpost.nagel.se, at https://agentur.nagel.se/ since 29 December 2026.

- **Edit a page:** change `content/en/<page>.html` and `content/sv/<page>.html` together. The first
  line of each is its title and description as JSON.
- **Build:** `node build.mjs` writes `dist/`. It needs no packages.
- **Preview:** `npm install`, then `npm run dev` (http://localhost:8787).
- **Deploy:** `npm run deploy`. It reads the Cloudflare token from `C:\Dev\nagel.se\deploy.env`, so the
  token is never in this repository.

The privacy statement must describe what the app actually does: update it, and its date, whenever
Agentur's handling of data changes (DESIGN.md section 13). The mail address on the pages,
agentur@nagel.se, must exist before the site is deployed. The fonts are nagel.se's (Inter and
Instrument Serif, SIL Open Font License, `static/fonts/OFL-*.txt`).
