<!-- SPDX-License-Identifier: GPL-2.0-or-later -->

# PISCO Play's mocks

Three directions for the launcher's look, clickable: [docs/design/launcher/](../../../docs/design/launcher/README.md)
says what each is and shows them. Effect UI with its kit for the behaviour (Tabs, Dialog, Drawer, Progress,
ListNavigation), Tailwind for the look; nothing is fetched. The games are in `src/games.ts`, the pretended chain
in `src/play.ts`, a game's title card in `src/TitleCard.ts`, and each direction in `src/directions/`.

```sh
pnpm --filter @pisco-cloud/launcher-mocks dev     # from cloud/
node scripts/shoot.mjs http://localhost:5173 ../../../docs/design/launcher/shots a-library=/shelf b-home=/couch@1280x800
```
