# Repository and website publication

Our project repository is https://github.com/elbah003/LCR-Meter-Project. The website source is in `site/`; the GitHub Pages workflow builds and deploys `site/dist`.

1. Clone the project repository for further work:

```sh
git clone https://github.com/elbah003/LCR-Meter-Project.git
cd LCR-Meter-Project
```

2. For subsequent local commits:

```sh
git push origin main
```

3. For GitHub Pages, open **Settings → Pages → Build and deployment → Source → GitHub Actions**. The included workflow builds and deploys the static site. The website uses relative asset/download links so it works below a repository subpath.
4. Our listed team is Ishaan Mehta, Ishaan Goyal, Mohamed Elbahrawy, and Pops Anim. Before public release, we should confirm redistribution rights, agree on a license, and add individual contributions if desired. We should add measured results only when supported by bench records.
5. Add an enclosure base STL and editable CAD if the team wants the repository to reproduce the complete enclosure. Add schematics, Gerbers, BOM and the MPLAB project when available; they were not part of this latest upload.

After a successful Pages deployment, the project website is expected at `https://elbah003.github.io/LCR-Meter-Project/`. This expected URL is not proof of publication. The local preview and optional private hosting are separate from GitHub Pages.
