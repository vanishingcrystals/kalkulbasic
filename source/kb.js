// Colours kalkülBASIC the way Plankton's edit window does.
// Used by make.mjs when the pages are built and by the edit window on the
// front page.
(function (root) {
  const KEYWORDS = new Set("%KEYWORDS%".split(" "));
  const COMMANDS = "%COMMANDS%".split("|");
  const TYPES = /^(INTEGER|REAL|DOUBLE|BOOLEAN|STRING|BITS?|TBUF|S0|S1)$/;
  const cmd = new RegExp("^(?:" + COMMANDS.map(c => c.replace(/\$/g, "\\$?").replace(/ /g, " +")).join("|") + ")(?![A-Za-z0-9_$])");

  const esc = s => s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
  const span = (c, s) => c ? `<i class=${c}>${esc(s)}</i>` : esc(s);

  function zuseRow(line) {
    const bar = line.indexOf("|");
    if (bar < 0) return esc(line);
    const label = line.slice(0, bar).trim();
    let out = span("z", line.slice(0, bar)) + span("o", "|");
    for (const m of line.slice(bar + 1).matchAll(/([VZR](?![A-Za-z]))|([^VZR]+|[VZR])/g))
      out += span(label || m[1] ? "z" : "", m[0]);
    return out;
  }

  function line(s, st) {
    if (st.zuse) {
      if (/^\s*END ZUSE/.test(s)) st.zuse = false; else return zuseRow(s);
    } else if (/^\s*ZUSE\s*$/.test(s)) st.zuse = true;
    if (/^\s*(END )?ZUSE\s*$/.test(s)) return span("k", s);
    let out = "", i = 0, m;
    while (i < s.length) {
      const r = s.slice(i);
      if (st.block) {
        const e = r.indexOf("'/");
        const t = e < 0 ? r : r.slice(0, e + 2);
        if (e >= 0) st.block = false;
        out += span("r", t); i += t.length; continue;
      }
      if (r.startsWith("/'")) { st.block = true; out += span("r", "/'"); i += 2; continue; }
      let c = "";
      if ((m = /^'.*/.exec(r)) || (m = /^REM(?= |$).*/.exec(r))) c = "r";
      else if ((m = /^[!$]?"(?:[^"]|"")*"?/.exec(r))) c = "s";
      else if (i === s.search(/\S/) && (m = /^#[A-Z]+/.exec(r))) c = "p";
      else if ((m = /^(?:&[HB][0-9A-Fa-f]+|&Z[L0]+|&O[0-7]+|\d+(?:\.\d+)?(?:e[+-]?\d+)?)/.exec(r))) c = "n";
      else if ((m = cmd.exec(r))) c = "c";
      else if ((m = /^S1\.\d+/.exec(r))) c = "t";
      else if ((m = /^[\p{L}_][\p{L}\p{N}_]*[$#%]?/u.exec(r))) {
        const w = m[0];
        c = TYPES.test(w) ? "t" : KEYWORDS.has(w) ? "k" : /^[VZR]\d+$/.test(w) ? "z"
          : /^[TCRM][A-Z][a-z]/.test(w) ? "t" : /^[KE][A-Z][a-z]/.test(w) ? "e" : /^i[A-Z]/.test(w) ? "f" : "";
      }
      else if ((m = /^[∀∃µ∧∨¬∈]/u.exec(r))) c = "k";
      else m = [r[0]];
      out += span(c, m[0]); i += m[0].length;
    }
    return out;
  }

  root.kbLines = src => { const st = {}; return src.split("\n").map(l => line(l, st)); };
  root.kbColour = src => root.kbLines(src).join("\n");
})(typeof globalThis !== "undefined" ? globalThis : window);
