# Website

[Live website](https://elbah003.github.io/LCR-Meter-Project/) · [Repository](https://github.com/elbah003/LCR-Meter-Project)

The site publishes automatically when changes are pushed to `main`. The source is in `site/`.

## Update

```sh
git add .
git commit -m "Update project website"
git push origin main
```

Deployment progress appears in the repository’s **Actions** tab. Pages uses **Settings → Pages → Source: GitHub Actions**.

## Local preview

```sh
python3 tools/prepare_assets.py
python3 tools/build_site.py
python3 -m http.server 8000 --directory site/dist
```

Open `http://localhost:8000` in Chrome.
