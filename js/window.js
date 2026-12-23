// The edit window on the front page.
import { load, kbc } from "./kbc.js";

const box = document.getElementById("window");
const text = box.querySelector("textarea"), paint = box.querySelector(".paint"), nums = box.querySelector(".nums");
const pane = box.querySelector(".pane"), where = box.querySelector(".where"), title = box.querySelector(".name");
const docs = [...box.querySelectorAll("[data-doc]")], views = [...box.querySelectorAll("[data-view]")];
const buf = Object.fromEntries(docs.map(d => [d.dataset.doc, document.getElementById("src-" + d.dataset.doc).textContent]));
let doc = docs[0].dataset.doc, view = "line", bad = new Set(), timer, turn = 0;
const esc = s => s.replace(/&/g, "&amp;").replace(/</g, "&lt;");

// kbc -zeilen keeps the line count, so the rows of a ZUSE block come out as
// empty lines; leave those out and give the new lines the block's indent
export function unfold(src, out) {
  const o = out.split("\n");
  let ind = null;
  return src.split("\n").flatMap((l, i) => {
    if (/^\s*ZUSE\s*$/.test(l)) { ind = /^\s*/.exec(l)[0]; return []; }
    if (/^\s*END ZUSE/.test(l)) { ind = null; return []; }
    if (ind === null) return [o[i]];
    return o[i].trim() ? [ind + o[i].trim()] : [];
  }).join("\n").trim();
}

function draw() {
  const lines = kbLines(text.value);
  paint.innerHTML = lines.map((l, i) => bad.has(i + 1) ? `<u>${l || " "}</u>` : l).join("\n") + "\n";
  nums.innerHTML = lines.map((_, i) => bad.has(i + 1) ? `<b>!</b>${i + 1}` : i + 1).join("\n");
  text.style.height = paint.style.minHeight = nums.offsetHeight + "px";
  caret();
}
function caret() {
  const a = text.value.slice(0, text.selectionStart).split("\n");
  where.textContent = `Ln ${a.length} Col ${[...a.at(-1)].length + 1}`;
}
async function check() {
  const me = ++turn, name = doc + ".kb", src = text.value;
  await load(new URL("./kbc.wasm", import.meta.url));
  const r = await kbc(["-check"], name, src);
  let show;
  if (view === "msg" || r.code) {
    show = r.err.split("\n").filter(l => l && !l.startsWith("kbc:")).map(l => {
      const m = /\((\d+)\) (error|warning)/.exec(l);
      return m ? `<button class=${m[2]} data-line=${m[1]}>${esc(l)}</button>` : esc(l) + "\n";
    }).join("");
    const e = (r.err.match(/\) error/g) || []).length, w = (r.err.match(/\) warning/g) || []).length;
    show += `Check finished: ${e} error(s), ${w} warning(s)`;
  } else if (view === "line") {
    show = esc(unfold(src, (await kbc(["-zeilen"], name, src)).out));
  } else {
    show = esc((await kbc(["-emit-c", "out.c"], name, src)).file("out.c").trim());
  }
  if (me !== turn) return;
  pick(views, "view", r.code ? "msg" : view);
  bad = new Set([...r.err.matchAll(/\((\d+)\) error/g)].map(m => +m[1]));
  pane.innerHTML = show;
  draw();
}
const later = ms => { clearTimeout(timer); timer = setTimeout(() => check().catch(() => { pane.textContent = "kbc could not be loaded. Reload the page to try again."; }), ms); };

function pick(list, key, val) { for (const b of list) b.setAttribute("aria-pressed", b.dataset[key] === val); }
docs.forEach(b => b.onclick = () => {
  buf[doc] = text.value; doc = b.dataset.doc; text.value = buf[doc]; bad = new Set();
  title.textContent = doc + ".kb"; pick(docs, "doc", doc); text.setSelectionRange(0, 0); draw(); later(0);
});
views.forEach(b => b.onclick = () => { view = b.dataset.view; later(0); });
pane.addEventListener("click", e => {
  const n = +e.target.dataset?.line; if (!n) return;
  const at = text.value.split("\n").slice(0, n - 1).join("\n").length + (n > 1 ? 1 : 0);
  text.focus(); text.setSelectionRange(at, at); caret();
});
text.addEventListener("input", () => { draw(); later(200); });
for (const e of ["keyup", "click", "focus"]) text.addEventListener(e, caret);
text.value = buf[doc];
draw();
