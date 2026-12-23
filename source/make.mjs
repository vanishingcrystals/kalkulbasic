// Builds the site from the kalkülBASIC and Plankton sources.
//   npm install marked
//   node source/make.mjs ../kalkulbasic ../plankton
import fs from "node:fs";
import path from "node:path";
import { execFileSync } from "node:child_process";
import { marked } from "marked";

const here = path.dirname(new URL(import.meta.url).pathname), out = path.join(here, "..");
const [KB, PL] = [process.argv[2] || "../kalkulbasic", process.argv[3] || "../plankton"].map(p => path.resolve(p));
const read = (...p) => fs.readFileSync(path.join(...p), "utf8").replace(/^\uFEFF/, "").replace(/\r/g, "");
const write = (f, s) => { fs.mkdirSync(path.dirname(path.join(out, f)), { recursive: true }); fs.writeFileSync(path.join(out, f), s); };
const esc = s => s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
const slug = s => s.toLowerCase().replace(/<[^>]+>|&\w+;/g, "").replace(/[^\p{L}\p{N}]+/gu, "-").replace(/^-|-$/g, "");
const SITE = "https://vanishingcrystals.github.io/kalkulbasic/";
const REPO = "https://github.com/vanishingcrystals/";

// ---- colouring
const words = read(KB, "docs/keywords.ini").split("\n").filter(l => /=/.test(l) && l[0] !== ";").map(l => l.split("="));
const KEY = words.filter(w => w[1].endsWith("keywords.htm")).map(w => w[0]);
const CMD = words.filter(w => !w[1].endsWith("keywords.htm")).map(w => w[0]).sort((a, b) => b.length - a.length);
const kb = read(here, "kb.js").replace("%KEYWORDS%", KEY.join(" ")).replace("%COMMANDS%", CMD.join("|"));
write("js/kb.js", kb);
(0, eval)(kb);
for (const f of ["kbc.js", "window.js", "site.js"]) write("js/" + f, read(here, f));

const SHELL = /^(kbc|make|cmake|ctest|node|npm)\b/m, PLAIN = /^(Panic|Leave) K/m;
const code = s => {
  s = s.replace(/\n+$/, "").replace(/\t/g, "    ");
  if (PLAIN.test(s)) return `<pre class=says tabindex=0>${esc(s)}</pre>`;
  if (SHELL.test(s) || /^\s*(\/\/ |bin\\|plankton\.exe)/m.test(s)) return `<pre tabindex=0>${esc(s)}</pre>`;
  return `<pre tabindex=0>${kbColour(s)}</pre>`;
};

// ---- markdown
const cmdIds = new Map();
let seen, heads;
const md = (src, link = s => s) => {
  seen = new Set(); heads = [];
  marked.use({
    renderer: {
      code({ text }) { return code(text); },
      codespan({ text }) { return `<code>${esc(text)}</code>`; },
      heading({ tokens, depth, text }) {
        let html = this.parser.parseInline(tokens);
        const m = /^(\d+(?:\.\d+)?)\.? (.*)$/.exec(html);
        let id = m ? "s" + m[1] : slug(text);
        while (seen.has(id)) id += "-2";
        seen.add(id);
        heads.push({ depth, id, n: m && m[1], html: m ? m[2] : html, text });
        if (m) html = `<span class=n>${m[1]}</span> ${m[2]}`;
        return `<h${depth} id="${id}">${html}</h${depth}>\n`;
      },
      table(t) {
        const cell = (c, tag) => `<${tag}>${this.parser.parseInline(c.tokens)}</${tag}>`;
        const head = t.header.some(c => c.text) ? `<thead><tr>${t.header.map(c => cell(c, "th")).join("")}</tr></thead>` : "";
        return `<div class=table tabindex=0><table>${head}<tbody>${t.rows.map(r => `<tr>${r.map(c => cell(c, "td")).join("")}</tr>`).join("\n")}</tbody></table></div>\n`;
      },
    },
  });
  return link(marked.parse(src));
};
const xref = h => h
  .replace(/\(section (\d+(?:\.\d+)?)\)/g, '(<a href="manual.html#s$1">section $1</a>)')
  .replace(/\bsection (\d+(?:\.\d+)?)(?![^<]*<\/a>)/g, '<a href="manual.html#s$1">section $1</a>')
  .replace(/(?:<code>)?(?:docs\/)?(COMMANDS|RUNTIME|MANUAL)\.md(?:<\/code>)?/g, (_, n) =>
    `<a href="${n.toLowerCase()}.html">${{ COMMANDS: "the command reference", RUNTIME: "the runtime notes", MANUAL: "the manual" }[n]}</a>`);

// ---- the frame every page shares
const MENU = [["index", "kalkülBASIC", "k"], ["plankton", "Plankton", "P"], ["manual", "Manual", "M"], ["commands", "Commands", "C"], ["examples", "Examples", "E"], ["help", "Help", "H"], ["download", "Download", "D"]];
const page = (name, { title, desc, body, side = "", cls = "", at = name, scripts = "" }) => {
  const menu = MENU.map(([f, t, k]) => `<a href="${f === "index" ? "./" : f + ".html"}" accesskey=${k.toLowerCase()}${f === at ? " aria-current=page" : ""}><b>${k}</b>${t.slice(1)}</a>`).join("\n");
  write(name + ".html", `<!DOCTYPE html>
<html lang=en>
<head>
<meta charset=utf-8>
<meta name=viewport content="width=device-width, initial-scale=1">
<title>${title}</title>
<meta name=description content="${desc}">
<link rel=canonical href="${SITE}${name === "index" ? "" : name + ".html"}">
<meta property=og:title content="${title}">
<meta property=og:description content="${desc}">
<meta property=og:image content="${SITE}img/card.png">
<meta property=og:type content=website>
<meta name=twitter:card content=summary_large_image>
<meta name=theme-color content="#c0c0c0">
<link rel=icon href="${name === "404" ? "/kalkulbasic/" : ""}img/icon.svg" type="image/svg+xml">
${name === "404" ? "<base href=/kalkulbasic/>\n" : ""}<link rel=preload href="fonts/routed-gothic-wide.woff2" as=font type="font/woff2" crossorigin>
<link rel=stylesheet href=style.css>
</head>
<body class="${cls}">
<a class=skip href="#content">Skip to the text</a>
<nav class=menu aria-label=Site>
${menu}
<a class=out href="${REPO}kalkulbasic" accesskey=g><b>G</b>itHub</a>
</nav>
${side ? `<div class=sheet>
<aside class=side>${side}</aside>
<main id=content>
${body}
</main>
</div>` : `<main id=content>
${body}
</main>`}
<footer class=keys>
<p>kalkülBASIC and Plankton are written by vsv <span class=heart>♡</span></p>
<p>Copyright © 2026 vanishingcrystals, <a href="${REPO}kalkulbasic/blob/main/LICENSE">MIT licence</a></p>
<p>Source: <a href="${REPO}kalkulbasic">kalkülBASIC</a>, <a href="${REPO}plankton">Plankton</a></p>
</footer>
<script src=js/site.js defer></script>${scripts}
</body>
</html>
`);
};
const contents = (label, items) => `<details open><summary>${label}</summary><ul>${items.map(i => `<li${i.sub ? " class=sub" : ""}><a href="${i.href}">${i.html}</a></li>`).join("\n")}</ul></details>`;
const books = now => `<ul class=books>${[["manual", "Language manual"], ["runtime", "Runtime notes"], ["grammar", "Grammar"]].map(([f, t]) => `<li><a href="${f}.html"${f === now ? " aria-current=page" : ""}>${t}</a></li>`).join("")}</ul>`;

// ---- manual, runtime notes, grammar
{
  let src = read(KB, "docs/MANUAL.md");
  src = src.replace(/^Copyright.*\n/m, "").replace(/^Contents\n[\s\S]*?\n---\n/m, "");
  const html = xref(md(src));
  page("manual", {
    title: "kalkülBASIC language manual", desc: "The complete manual of the kalkülBASIC language: types, plans, W loops, leaves and traps, active objects, ZUSE blocks and the compiler kbc.",
    side: books("manual") + contents("Contents", heads.filter(h => h.depth === 2).map(h => ({ href: "#" + h.id, html: `<span class=n>${h.n}</span>${h.html}` }))), cls: "doc", body: html,
  });
}
{
  const html = xref(md(read(KB, "docs/RUNTIME.md")));
  page("runtime", {
    title: "kalkülBASIC runtime notes", desc: "Exit codes, panic categories, system error codes and memory in programs built with kbc.",
    side: books("runtime") + contents("Contents", heads.filter(h => h.depth === 2).map(h => ({ href: "#" + h.id, html: h.html }))), cls: "doc", body: html, at: "manual",
  });
  page("grammar", {
    title: "kalkülBASIC grammar", desc: "The syntax of kalkülBASIC in EBNF.", side: books("grammar"), cls: "doc", at: "manual",
    body: `<h1>Grammar</h1><p>The syntax in EBNF. The file <a href="${REPO}kalkulbasic/blob/main/docs/keywords.ini">keywords.ini</a> lists the keywords and commands for editors; <code>kbc -keywords</code> writes it.</p><pre tabindex=0>${esc(read(KB, "docs/grammar.ebnf")).replace(/\(\*[\s\S]*?\*\)/g, m => `<i class=r>${m}</i>`)}</pre>`,
  });
}

// ---- commands
{
  const src = read(KB, "docs/COMMANDS.md").replace(/^## Index\n[\s\S]*?\n---\n/m, "");
  let html = xref(md(src));
  const groups = [];
  for (const h of heads) {
    if (h.depth === 2) groups.push({ ...h, cmds: [] });
    if (h.depth === 3) { groups.at(-1).cmds.push(h); for (const w of [h.text, ...h.text.split(/, | (?=(?:COS|TAN)\b)/)]) cmdIds.set(w.trim(), h.id); }
  }
  html = html.replace(/See also: ([^<]+)/g, (_, l) => "See also: " + l.split(/, */).map(n => cmdIds.has(n.trim()) ? `<a href="#${cmdIds.get(n.trim())}">${n.trim()}</a>` : n).join(", "));
  // one <section> per command, so that the filter can hide it
  html = html.replace(/<h3 id="([^"]+)">([\s\S]*?)<\/h3>([\s\S]*?)(?=<h[23] |$)/g, (_, id, t, rest) =>
    `<section class=cmd id="${id}" data-name="${t.toUpperCase()}"><h3>${t}</h3>${rest.trim()}</section>\n`)
    .replace(/<h2 id="([^"]+)">([\s\S]*?)<\/h2>([\s\S]*?)(?=<section|<h2|$)/g, "<div class=group><h2 id=\"$1\">$2</h2>$3</div>\n");
  const side = `<form role=search onsubmit="return false"><label for=find>Find a command</label><input id=find type=search autocomplete=off spellcheck=false></form>` +
    groups.map(g => `<details open><summary>${g.html}</summary><ul class=names>${g.cmds.map(c => `<li><a href="#${c.id}">${c.html}</a></li>`).join("")}</ul></details>`).join("");
  page("commands", { title: "kalkülBASIC command reference", desc: "Every builtin command and function of kalkülBASIC with its parameters, result and an example.", side, cls: "doc", body: html + "<p id=none hidden>No command has that in its name. The keywords of the language itself, such as PRINT and TRAP, are in <a href=manual.html>the manual</a>.</p>" });
}

// ---- examples
{
  const TEXT = JSON.parse(read(here, "examples.json"));
  let body = `<h1>Example programs</h1><p>These come with kbc and with Plankton, in the <code>examples</code> folder. The output under each one is what the program printed.</p>`, side = "";
  for (const dir of ["zuse", "basics", "objects", "console"]) {
    const names = Object.keys(TEXT).filter(n => fs.existsSync(path.join(KB, "examples", dir, n + ".kb")));
    side += `<details open><summary>${dir}</summary><ul class=names>${names.map(n => `<li><a href="#${n}">${n}</a></li>`).join("")}</ul></details>`;
    for (const n of names) {
      const o = path.join(here, "output", n + ".txt");
      body += `<h2 id="${n}">${n}.kb</h2><p>${TEXT[n]}</p>${code(read(KB, "examples", dir, n + ".kb"))}` + (fs.existsSync(o) ? `<pre class=says tabindex=0 aria-label="Output of ${n}.kb">${esc(read(o).trimEnd())}</pre>` : "");
    }
  }
  page("examples", { title: "kalkülBASIC example programs", desc: "The example programs that come with kalkülBASIC, with their output.", side, cls: "doc", body });
}

// ---- Plankton's help (its own help format)
{
  const topics = [];
  for (const f of ["plankton.txt", "zelle.txt"])
    for (const t of read(PL, "docs/src", f).split(/^@topic /m).slice(1)) {
      const [id, ...rest] = t.split("\n");
      topics.push({ id: id.trim(), title: rest.find(l => l.startsWith("@title")).slice(7), text: rest.filter(l => !l.startsWith("@")).join("\n").trim() });
    }
  const known = new Map(topics.map(t => [t.id, "#" + slug(t.title)]));
  known.set("RUNTIME-PANIC-CATEGORIES", "runtime.html#panic-categories");
  const inline = s => esc(s).replace(/`([^`]+)`/g, "<code>$1</code>").replace(/\{([^|}]+)\|([^}]+)\}/g, (_, l, t) => known.has(t) ? `<a href="${known.get(t)}">${l}</a>` : l);
  const block = b => {
    const ls = b.split("\n");
    if (ls.every(l => /^\t|^$/.test(l))) return code(ls.map(l => l.slice(1)).join("\n"));
    if (/^  \S/.test(ls[0])) {
      const rows = [];
      for (const l of ls) {
        const m = /^ {2}(\S.*?)(?: {2,}(.*))?$/.exec(l);
        if (/^ {2}\S/.test(l) && m) rows.push([m[1], m[2] || ""]);
        else rows.at(-1)[1] += " " + l.trim();
      }
      if (rows.every(r => !r[1])) return `<ul>${rows.map(r => `<li>${inline(r[0])}</li>`).join("")}</ul>`;
      return `<div class=table tabindex=0><table class=defs><tbody>${rows.map(([a, b]) => {
        let m = /^(\S+(?: all)?) +(\S+) {2,}(.*)$/.exec(a + "  " + b) || null;
        if (m && /F9$/.test(m[1]) && / {2,}/.test(b)) { const [x, ...y] = b.split(/ {2,}/); return `<tr><td>${inline(a)} ${inline(x)}</td><td>${inline(y.join(" "))}</td></tr>`; }
        return `<tr><td>${inline(a)}</td><td>${inline(b)}</td></tr>`;
      }).join("\n")}</tbody></table></div>`;
    }
    return `<p>${inline(ls.join(" "))}</p>`;
  };
  let body = "<h1>Plankton help</h1><p>The same text as in the IDE, where F1 opens it at the word under the caret.</p>";
  for (const t of topics) {
    let first = true;
    const parts = t.text.replace(/^More:\n(?: {2}\{.*\n?)+/m, "").replace(/^Screen.*$/m, m => m).split(/^(# .*)$/m);
    body += `<h2 id="${slug(t.title)}">${esc(t.title)}</h2>`;
    for (const p of parts) {
      if (p.startsWith("# ")) { if (!first) body += `<h3>${esc(p.slice(2))}</h3>`; first = false; continue; }
      // a paragraph ends at an empty line, or where indented lines begin
      const bl = []; let kind = null;
      for (const l of p.split("\n")) {
        const k = /^\t/.test(l) ? "t" : /^ {2}/.test(l) ? "i" : l === "" ? (kind === "t" ? "t" : null) : /^[A-Z][\w ]{0,24}$/.test(l) ? "h" : "p";
        if (k === null || k !== kind) { if (k !== null) bl.push([]); kind = k; }
        if (k !== null) bl.at(-1).push(l);
      }
      for (const b of bl) {
        while (b.length && b.at(-1) === "") b.pop();
        if (!b.length) continue;
        body += b.length === 1 && /^[A-Z][\w ]{0,24}$/.test(b[0]) ? `<h3>${b[0]}</h3>` : block(b.join("\n"));
      }
    }
  }
  const li = r => topics.filter(r).map(t => ({ href: "#" + slug(t.title), html: esc(t.title) }));
  page("help", { title: "Plankton help", desc: "Help for the Plankton IDE: keys, editing, projects, building, debugging, settings and the Zelle class library.", side: contents("Plankton", li(t => !t.id.startsWith("ZELLE"))) + contents("Zelle", li(t => t.id.startsWith("ZELLE"))), cls: "doc", body });
}

// ---- pages written by hand
const sample = n => read(here, "samples", n + ".kb").trimEnd();
const fill = s => s
  .replace(/\{\{code (\w+)\}\}/g, (_, n) => code(sample(n)))
  .replace(/\{\{raw (\w+)\}\}/g, (_, n) => esc(sample(n)))
  .replace(/\{\{src (\w+)\}\}/g, (_, n) => sample(n))
  .replace(/\{\{paint (\w+)\}\}/g, (_, n) => kbColour(sample(n)))
  .replace(/\{\{nums (\w+)\}\}/g, (_, n) => sample(n).split("\n").map((_, i) => i + 1).join("\n"))
  .replace(/\{\{changes\}\}/g, () => read(KB, "docs/CHANGES.txt").split(/^Version /m).slice(1).map(v => {
    const [n, ...r] = v.split("\n");
    let h = `<h3 id="v${n.trim()}">kbc ${n.trim()}</h3>`, items = null;
    const flush = () => { if (items) h += `<ul>${items.map(i => `<li>${esc(i)}</li>`).join("")}</ul>`; items = null; };
    for (const l of r) {
      if (l.startsWith("- ")) (items ||= []).push(l.slice(2));
      else if (/^ {2}/.test(l) && items) items[items.length - 1] += " " + l.trim();
      else if (l.trim()) { flush(); h += `<p>${esc(l.trim())}</p>`; }
    }
    flush();
    return h;
  }).join(""));
for (const f of fs.readdirSync(path.join(here, "pages"))) {
  const m = /^<!--\n([\s\S]*?)\n-->\n([\s\S]*)$/.exec(read(here, "pages", f));
  const meta = Object.fromEntries(m[1].split("\n").map(l => [l.slice(0, l.indexOf(":")), l.slice(l.indexOf(":") + 1).trim()]));
  const body = fill(m[2]), cut = body.split("<!-- side -->\n");
  page(f.replace(".html", ""), { ...meta, body: cut.at(-1), side: cut.length > 1 ? cut[0] : "", scripts: (meta.scripts || "").split(" ").filter(Boolean).map(s => s === "window" ? "\n<script src=js/kb.js></script>\n<script type=module src=js/window.js></script>" : "").join("") });
}

fs.copyFileSync(path.join(here, "style.css"), path.join(out, "style.css"));
const pages = ["", "plankton.html", "manual.html", "commands.html", "examples.html", "help.html", "download.html", "runtime.html", "grammar.html"];
write("sitemap.xml", `<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n${pages.map(p => `<url><loc>${SITE}${p}</loc></url>`).join("\n")}\n</urlset>\n`);
write(".nojekyll", "");
