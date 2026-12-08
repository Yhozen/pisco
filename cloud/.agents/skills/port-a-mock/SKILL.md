---
name: port-a-mock
description: Port one screen of the store's mocks (docs/design/store/) to an Effect UI page in cloud/apps/store. Use when you build a store page or component (SiteBar, AppCard, Poster, Stage, FileDrop, BuildStep...) from its mock, or check one against its screenshot.
---

# Port a mock to an Effect UI page

The mocks in `docs/design/store/` are the design (direction "Index"). A port keeps how they look and moves what
they do into Effect UI's shape: a Model, Messages, `update`, `view`. Read `cloud/apps/store/AGENTS.md` and
`node_modules/effect/ai-docs/src/90_ui/01_basics/LLMS.md` first.

## 1. Find the mock's parts

- The markup is in the screen's `.html` and in `store.js`, one function per component (`siteBar`, `appCard`,
  `poster`, `levelMeter`...). The data is `data.js`: what `index.json` and the listings will give.
- The look is the mock's `store.css`, one block per component, and `tokens.css`. The store does not import them:
  `tokens.css` is `cloud/apps/store/src/theme.css` (Tailwind's theme), and each block of `store.css` becomes the
  Tailwind classes of the part that draws it. Start from `src/ui/style.ts` (type roles, layout, `button`), then a
  part already ported (`src/components/marks.ts`, `Poster.ts`). State the mock styles through `data-*` attributes
  stays an attribute, read by a variant (`data-[state=done]:`, `data-drag-over:`).
- Where the kit has the same part (Tabs, ToggleGroup, Progress, Meter, FileDrop, Dialog, Toast, Tooltip,
  Collapsible), use the kit's part and its `data-*` attributes; read its module's JSDoc in
  `node_modules/effect/src/ui/kit/` for its parts and attributes.

## 2. Decide what is a component and what is a view function

- No state of its own (SiteBar, TabBar, SiteFoot, KindBadge, Poster, AppCard): a view function `(h, ...) => node`,
  as `src/components/SiteBar.ts`.
- State, a Command or a mount (ThemeSwitch, Stage, Player, FileDrop): a component, as
  `src/components/ThemeSwitch.ts`. Its Model is a Schema; a state is a literal or tagged union, never booleans.
- What `store.js` reads from `location`, `localStorage` or `matchMedia` is not known when the page is made. The
  server renders a neutral state ("unknown") and a mount reads the real one in the browser. Never read the browser
  in `init` or `view`: the hydration would not match.
- Numbers on the screen (megabytes, seconds, levels) come from the catalogue. If the catalogue lacks one, the page
  waits for the catalogue to have it (`docs/spec/catalogue.md`); it is never typed in.

## 3. Pages are made at build time

A new page is a route in `src/routes.ts`, a branch of `StoreRoute.match` in `src/App.ts`, its title in `App`'s
`head`, and its path in `prerender` (`src/entry.server.ts`). `pnpm --filter @pisco-cloud/store build` writes
`dist/<path>.html`; open it with scripts off: it must read and its links must work.

## 4. Test it

- A Scene for the page, by role and name (`test/App.scene.test.ts`); a Story or a Scene for each `update` branch
  (`test/ThemeSwitch.scene.test.ts`). Plant a wrong branch and watch the test fail (`test-behaviour`).
- `test/render.test.ts` renders the page as the build does: assert what a person with no scripts gets.

## 5. Compare with the screenshot

`docs/design/store/shots/<screen>-<desktop|tablet|phone>-<light|dark>.webp`. Build, run `vp preview` in
`cloud/apps/store`, and look at the page at 1280, 768 and 375 pixels wide, light and dark (`?theme=dark`). The
mocks' screenshots used Inter, Source Serif 4 and JetBrains Mono in place of the Mac's fonts: small differences of
type are expected; differences of layout, colour or spacing are not.

What the port changes on purpose goes in the pull request with a before and after: the logo in place of the dot
was the first.
