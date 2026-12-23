// Marks the section being read in the contents, and filters the command list.
const links = [...document.querySelectorAll(".side a[href^='#']")];
if (links.length && "IntersectionObserver" in window) {
  const byId = new Map(links.map(a => [decodeURIComponent(a.hash.slice(1)), a]));
  const heads = [...document.querySelectorAll("main [id]")].filter(h => byId.has(h.id));
  let now;
  const mark = () => {
    let h = heads[0];
    for (const x of heads) if (x.getBoundingClientRect().top < 120) h = x; else break;
    if (h === now) return;
    now = h;
    links.forEach(a => a.removeAttribute("aria-current"));
    const a = byId.get(h.id), side = a.closest(".side");
    a.setAttribute("aria-current", "true");
    if (side.scrollHeight > side.clientHeight) side.scrollTop = a.offsetTop - side.clientHeight / 2;
  };
  addEventListener("scroll", () => requestAnimationFrame(mark), { passive: true });
  mark();
}
const find = document.getElementById("find");
if (find) {
  const none = document.getElementById("none");
  find.addEventListener("input", () => {
    const q = find.value.trim().toUpperCase();
    let n = 0;
    for (const s of document.querySelectorAll("section.cmd")) {
      s.hidden = !s.dataset.name.includes(q); if (!s.hidden) n++;
      const a = document.querySelector(`.side a[href="#${s.id}"]`); if (a) a.hidden = s.hidden;
    }
    for (const h of document.querySelectorAll(".group")) h.hidden = !!q;
    none.hidden = n > 0;
  });
}
const f = document.getElementById("formula");
if (f) {
  const parts = document.querySelectorAll("[data-i]");
  const hot = i => parts.forEach(p => p.classList.toggle("hot", p.dataset.i === i));
  for (const p of parts) { p.addEventListener("pointerenter", () => hot(p.dataset.i)); p.addEventListener("pointerleave", () => hot(null)); }
}
