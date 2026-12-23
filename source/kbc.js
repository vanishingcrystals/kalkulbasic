// Runs kbc.wasm on one source file held in memory.
// kbc(["-check"], "max.kb", text) -> { code, out, err, file }
let mod;
const enc = new TextEncoder(), dec = new TextDecoder();
class Exit { constructor(c) { this.code = c; } }

export async function load(url) {
  if (!mod) mod = WebAssembly.compile(await (await fetch(url)).arrayBuffer());
  return mod = await mod;
}

export async function kbc(options, name, text) {
  const files = { [name]: enc.encode(text) };
  const args = ["kbc", ...options, name].map(a => enc.encode(a + "\0"));
  const fds = [null, { out: [] }, { out: [] }, { dir: true }];
  let mem;
  const v = () => new DataView(mem.buffer), u8 = () => new Uint8Array(mem.buffer);
  const str = (p, n) => dec.decode(u8().slice(p, p + n));
  const wasi = {
    args_sizes_get(n, size) { v().setUint32(n, args.length, true); v().setUint32(size, args.reduce((a, b) => a + b.length, 0), true); return 0; },
    args_get(ptrs, buf) { for (const a of args) { v().setUint32(ptrs, buf, true); u8().set(a, buf); ptrs += 4; buf += a.length; } return 0; },
    environ_sizes_get(n, size) { v().setUint32(n, 0, true); v().setUint32(size, 0, true); return 0; },
    environ_get() { return 0; },
    fd_prestat_get(fd, p) { if (fd !== 3) return 8; v().setUint8(p, 0); v().setUint32(p + 4, 1, true); return 0; },
    fd_prestat_dir_name(fd, p) { u8()[p] = 47; return 0; },
    fd_fdstat_get(fd, p) {
      if (!fds[fd]) return 8;
      u8().fill(0, p, p + 24);
      v().setUint8(p, fds[fd].dir ? 3 : fd < 3 ? 2 : 4);
      v().setBigUint64(p + 8, 0x1fffffffn, true); v().setBigUint64(p + 16, 0x1fffffffn, true);
      return 0;
    },
    fd_fdstat_set_flags() { return 0; },
    path_open(dir, look, p, n, oflags, r1, r2, fdflags, out) {
      const f = str(p, n).replace(/^\.?\//, "");
      if (oflags & 1) files[f] = new Uint8Array(0);
      if (!files[f]) return 44;
      fds.push({ name: f, pos: 0 }); v().setUint32(out, fds.length - 1, true); return 0;
    },
    fd_read(fd, iov, n, out) {
      const f = fds[fd]; if (!f || !f.name) return 8;
      let got = 0;
      for (; n--; iov += 8) {
        const p = v().getUint32(iov, true), len = v().getUint32(iov + 4, true);
        const part = files[f.name].subarray(f.pos, f.pos + len);
        u8().set(part, p); f.pos += part.length; got += part.length;
      }
      v().setUint32(out, got, true); return 0;
    },
    fd_write(fd, iov, n, out) {
      const f = fds[fd]; if (!f) return 8;
      let put = 0;
      for (; n--; iov += 8) {
        const p = v().getUint32(iov, true), len = v().getUint32(iov + 4, true), part = u8().slice(p, p + len);
        if (f.out) f.out.push(part);
        else { const a = new Uint8Array(f.pos + len); a.set(files[f.name].subarray(0, f.pos)); a.set(part, f.pos); files[f.name] = a; f.pos += len; }
        put += len;
      }
      v().setUint32(out, put, true); return 0;
    },
    fd_seek(fd, off, whence, out) {
      const f = fds[fd]; if (!f || !f.name) return 70;
      f.pos = Number(off) + (whence === 1 ? f.pos : whence === 2 ? files[f.name].length : 0);
      v().setBigUint64(out, BigInt(f.pos), true); return 0;
    },
    fd_close(fd) { if (fd > 3) fds[fd] = null; return 0; },
    path_create_directory: () => 63, path_readlink: () => 44, path_remove_directory: () => 44, path_unlink_file: () => 44,
    proc_exit(c) { throw new Exit(c); },
  };
  const inst = await WebAssembly.instantiate(mod, { wasi_snapshot_preview1: wasi });
  mem = inst.exports.memory;
  let code = 0;
  try { inst.exports._start(); } catch (e) { if (!(e instanceof Exit)) throw e; code = e.code; }
  const text_ = f => dec.decode(new Uint8Array(f.out.flatMap(a => [...a])));
  return { code, out: text_(fds[1]), err: text_(fds[2]), file: n => files[n] ? dec.decode(files[n]) : "" };
}
