// SPDX-License-Identifier: GPL-2.0-or-later
// tools/toml.mjs: a TOML reader for the repository's own files (parts.toml, recipes/<app>/listing.toml), which the
// tools read without a dependency. What it reads: tables ([a.b]) and arrays of tables ([[a]]), bare and quoted keys,
// dotted keys, strings ("...", '...', """...""" and '''...'''), integers, floats, booleans, arrays (over several
// lines, nested) and inline tables. Dates are not read. A key given twice, or a value it cannot read, is an error that
// names the line.
export function parseToml(text, file = 'toml') {
  const root = {}; let cur = root, i = 0, line = 1;
  const fail = (m) => { throw new Error(`${file}:${line}: ${m}`); };
  const peek = () => text[i];
  const ws = () => { while (i < text.length && (text[i] === ' ' || text[i] === '\t')) i++; };
  const wsnl = () => { for (;;) { ws(); if (text[i] === '#') { while (i < text.length && text[i] !== '\n') i++; } if (text[i] === '\n' || text[i] === '\r') { if (text[i] === '\n') line++; i++; continue; } break; } };
  const endOfLine = () => { ws(); if (text[i] === '#') while (i < text.length && text[i] !== '\n') i++; if (i < text.length && text[i] !== '\n' && text[i] !== '\r') fail(`unexpected ${JSON.stringify(text[i])}`); };
  const bareKey = () => { const m = /^[A-Za-z0-9_-]+/.exec(text.slice(i)); if (!m) fail('a key is expected'); i += m[0].length; return m[0]; };
  const key = () => { const parts = []; for (;;) { ws(); parts.push(peek() === '"' || peek() === "'" ? str() : bareKey()); ws(); if (peek() !== '.') return parts; i++; } };
  const ESC = { b: '\b', t: '\t', n: '\n', f: '\f', r: '\r', '"': '"', '\\': '\\' };
  function str() {
    const q = peek(), multi = text.startsWith(q.repeat(3), i);
    i += multi ? 3 : 1; if (multi && text[i] === '\n') { i++; line++; }
    let s = '';
    for (;;) {
      if (i >= text.length) fail('a string is not closed');
      if (multi ? text.startsWith(q.repeat(3), i) : text[i] === q) { i += multi ? 3 : 1; return s; }
      const c = text[i++];
      if (c === '\n') { if (!multi) fail('a newline in a string'); line++; }
      if (c === '\\' && q === '"') {
        const e = text[i++];
        if (e in ESC) s += ESC[e];
        else if (e === 'u' || e === 'U') { const n = e === 'u' ? 4 : 8; s += String.fromCodePoint(parseInt(text.slice(i, i + n), 16)); i += n; }
        else if (multi && /\s/.test(e)) { i--; while (/\s/.test(text[i])) { if (text[i] === '\n') line++; i++; } }
        else fail(`unknown escape \\${e}`);
      } else s += c;
    }
  }
  function value() {
    ws(); const c = peek();
    if (c === '"' || c === "'") return str();
    if (c === '[') { i++; const a = []; for (;;) { wsnl(); if (peek() === ']') { i++; return a; } a.push(value()); wsnl(); if (peek() === ',') { i++; continue; } wsnl(); if (peek() !== ']') fail('"," or "]" expected in an array'); } }
    if (c === '{') { i++; const t = {}; ws(); if (peek() === '}') { i++; return t; } for (;;) { const k = key(); ws(); if (peek() !== '=') fail('"=" expected'); i++; put(t, k, value()); ws(); if (peek() === ',') { i++; continue; } if (peek() === '}') { i++; return t; } fail('"," or "}" expected in an inline table'); } }
    const m = /^(true|false|[+-]?(?:0x[0-9a-fA-F_]+|[0-9_]+(?:\.[0-9_]+)?(?:[eE][+-]?[0-9]+)?))/.exec(text.slice(i));
    if (!m) fail(`a value is expected, not ${JSON.stringify(text.slice(i, i + 12))}`);
    i += m[0].length;
    if (m[0] === 'true' || m[0] === 'false') return m[0] === 'true';
    const n = Number(m[0].replace(/_/g, '')); if (Number.isNaN(n)) fail(`not a number: ${m[0]}`); return n;
  }
  function put(t, k, v) {
    for (const p of k.slice(0, -1)) { if (t[p] === undefined) t[p] = {}; else if (typeof t[p] !== 'object' || Array.isArray(t[p])) fail(`${k.join('.')}: ${p} is not a table`); t = t[p]; }
    const last = k[k.length - 1]; if (Object.hasOwn(t, last)) fail(`${k.join('.')} is given twice`); t[last] = v;
  }
  function table(k, array) {
    let t = root;
    k.forEach((p, n) => {
      if (n === k.length - 1 && array) { if (t[p] === undefined) t[p] = []; if (!Array.isArray(t[p])) fail(`${k.join('.')} is not an array of tables`); const o = {}; t[p].push(o); t = o; return; }
      if (t[p] === undefined) t[p] = {};
      t = Array.isArray(t[p]) ? t[p][t[p].length - 1] : t[p];
      if (typeof t !== 'object') fail(`${k.join('.')}: ${p} is not a table`);
    });
    return t;
  }
  for (;;) {
    wsnl(); if (i >= text.length) return root;
    if (peek() === '[') {
      const array = text[i + 1] === '['; i += array ? 2 : 1; const k = key();
      if (!text.startsWith(array ? ']]' : ']', i)) fail('"]" expected'); i += array ? 2 : 1; cur = table(k, array); endOfLine(); continue;
    }
    const k = key(); ws(); if (peek() !== '=') fail('"=" expected'); i++; put(cur, k, value()); endOfLine();
  }
}
