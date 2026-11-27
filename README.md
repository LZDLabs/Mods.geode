# LZ Mods

The official website and release directory for LZ mods made for Geometry Dash.

LZ is an independent development label. Our mods are built for the Geode mod loader.

## Website

The site is a static GitHub Pages project. It reads the `.geode` packages stored in the `mods/` directory and lists them automatically.

## Publishing a mod

1. Build the mod with the Geode SDK.
2. Add the finished `.geode` package to `mods/`.
3. Use a clear filename, preferably the mod ID and version.
4. Commit and push the file to the `main` branch.

The catalogue checks the folder on GitHub and displays available packages automatically. No website code changes are needed for a new upload.

## Project structure

- `index.html` — website layout
- `assets/` — styles, scripts and site icon
- `mods/` — downloadable Geode packages
- `.github/workflows/pages.yml` — GitHub Pages deployment

## Deployment

In the repository settings, open **Pages** and set the build and deployment source to **GitHub Actions**. The workflow publishes the site whenever changes are pushed to `main`.

The website will be available at:

`https://lzdlabs.github.io/Mods.geode/`

## Rights and permissions

© 2026 LZ. All rights reserved.

The LZ name, branding, website design, source code, documentation and mod packages are proprietary materials of LZ unless a separate written license says otherwise. No permission is granted to copy, modify, redistribute, repackage, sell, sublicense or create derivative works from these materials.

Access to this public repository does not grant ownership or a license to reuse its contents. All rights not expressly granted are reserved.

For permissions, contact the LZ team before using any LZ material.

## Third-party projects

Geometry Dash is developed by RobTop Games. Geode is a separate mod loader and modding SDK. LZ is an independent project and is not affiliated with or endorsed by RobTop Games or the Geode team.