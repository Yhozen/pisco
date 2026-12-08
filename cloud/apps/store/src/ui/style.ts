// SPDX-License-Identifier: GPL-2.0-or-later
// The store's parts that more than one page draws, as Tailwind classes (the tokens are in theme.css). A page joins
// them with its own: `h.div.class(card, "p-6")`. Each string is written whole, as Tailwind finds classes by reading
// the source; a class is never made by joining pieces.

// ---- Type roles ----
export const display = "text-2xl font-semibold";
export const title = "text-xl font-semibold";
export const heading = "text-lg font-semibold";
export const appName = "font-serif font-semibold tracking-[-0.01em]";
export const label = "text-xs font-medium tracking-[0.04em] uppercase text-muted";
export const small = "text-sm";
export const lede = "max-w-[38em] text-lg leading-[1.45] tracking-[-0.005em] text-ink-2";
export const num = "font-mono tabular-nums tracking-normal";
export const muted = "text-muted";
export const prose = "max-w-[40em] [&_p+p]:mt-3";

// ---- Layout ----
export const page = "mx-auto max-w-page px-gutter";
export const section = "border-t border-rule py-12";
export const sectionHead = "mb-6 flex flex-wrap items-baseline justify-between gap-4";
export const row = "flex flex-wrap items-center gap-3";

// A column of parts, each a little below the one before (the gap is the caller's to change: "gap-2")
export const stack = "grid content-start";

export const card = "rounded-lg border border-rule bg-surface";

// A card with room inside: an app page's side panels, the end of a build
export const panel = "grid rounded-lg border border-rule bg-surface p-6";

// The apps as cards, as many across as fit
// The cards come in one after another, a little apart (sibling-index() where the browser has it; at once elsewhere)
export const appGrid =
  "grid grid-cols-[repeat(auto-fill,minmax(min(100%,15.5rem),1fr))] gap-x-6 gap-y-8 *:motion-safe:animate-arrive *:[animation-delay:min(calc((sibling-index()_-_1)*35ms),280ms)]";

// Terms and what they are, typeset as a table with a rule above each pair
export const facts =
  "grid grid-cols-[minmax(7rem,max-content)_1fr] text-sm/[1.55] *:border-t *:border-rule *:py-[0.6rem] [&>dd]:min-w-0 [&>dd]:text-ink [&>dd]:wrap-anywhere [&>dt]:pr-4 [&>dt]:text-muted";

// The one plain sentence that matters (about files, about PISCO found here), with its icon
export const promise =
  "grid grid-cols-[auto_1fr] items-start gap-3 rounded-md border border-rule bg-surface p-4 text-sm/[1.55] tracking-normal [&_svg]:mt-[0.1rem] [&_svg]:size-5 [&_svg]:text-level-plays";

// A choice of a few, as pressed buttons in a tray (filters, a system's lines)
export const toggleGroup = "inline-flex flex-wrap gap-1 rounded-md bg-surface-2 p-[3px]";

export const toggle =
  "inline-flex cursor-pointer items-center gap-[0.45em] rounded-[7px] border-0 bg-transparent px-3 py-2 text-sm leading-none font-medium tracking-normal text-ink-2 transition-transform duration-(--t-press) ease-out active:scale-[0.97] data-pressed:bg-surface data-pressed:text-ink data-pressed:shadow-1";

// ---- Button ----
type Tone = "default" | "primary" | "power" | "quiet";

type Size = "md" | "lg" | "sm" | "icon";

const buttonBase =
  "inline-flex cursor-pointer select-none items-center justify-center gap-[0.5em] whitespace-nowrap border leading-none font-medium tracking-normal no-underline transition-[transform,background-color,border-color,filter] duration-(--t-press) ease-out [-webkit-tap-highlight-color:transparent] active:scale-[0.97] disabled:cursor-not-allowed disabled:opacity-45 disabled:active:scale-100 data-disabled:cursor-not-allowed data-disabled:opacity-45";

const tones: Record<Tone, string> = {
  default: "border-rule-strong bg-surface text-ink hover:border-ink-2",
  primary: "border-ink bg-ink text-paper hover:brightness-[1.08]",
  power: "border-power bg-power font-semibold text-power-ink hover:brightness-[1.08]",
  quiet: "border-transparent bg-transparent text-ink hover:bg-surface-2",
};

const sizes: Record<Size, string> = {
  md: "min-h-10 rounded-sm px-4 text-sm",
  lg: "min-h-12 rounded-md px-5 text-md",
  sm: "min-h-8 rounded-sm px-3 text-xs",
  icon: "size-10 rounded-sm px-0 text-sm",
};

export const button = (tone: Tone = "default", size: Size = "md") => `${buttonBase} ${tones[tone]} ${sizes[size]}`;

// A button that reads as a link in a sentence
export const linkButton =
  "cursor-pointer border-0 bg-transparent p-0 text-ink underline decoration-[color-mix(in_oklab,currentColor_35%,transparent)] underline-offset-[0.18em] hover:decoration-current";

export const icon = "size-[1.1em] flex-none";

// ---- What arrives: a short rise and a fade (theme.css, arrive), none with reduced motion ----
export const arrive = "motion-safe:animate-arrive";
