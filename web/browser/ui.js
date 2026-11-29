// SPDX-License-Identifier: GPL-2.0-or-later
// Small helpers of the page's state panel, teleport and timeline (state.js, teleport.js, timeline.js)
export const el = (tag, props = {}, ...kids) => { const e = Object.assign(document.createElement(tag), props); e.append(...kids.filter((k) => k !== null && k !== undefined && k !== false)); return e; };
export const MiB = (n) => `${(n / 1048576).toFixed(1)} MiB`;
export const MB = (n) => (n < 1e6 ? `${(n / 1e3).toFixed(0)} kB` : `${(n / 1e6).toFixed(1)} MB`);
export const ms = (t) => `${((performance.now() - t) / 1000).toFixed(1)} s`;
export const when = (iso) => { const d = new Date(iso); if (isNaN(d)) return iso || '?'; const today = d.toDateString() === new Date().toDateString();
  return today ? d.toLocaleTimeString([], { hour12: false }) : d.toLocaleString([], { dateStyle: 'medium', timeStyle: 'medium', hour12: false }); };
