// Wii Store friends: profiles with a friend code, mutual friends, group and private chat.
// Plain HTTP on purpose: the Wii has no TLS. Same line protocol as the home rooms:
//   POST /v1/friends   body: id|nick|icon|bio|op|value
//   ops: poll, say (value "@nick text" is private), invite, play, add (value = friend code), remove
//   reply lines: C|mycode   P|nick|online|fav|icon|bio   G|nick|game   M|from|to|kind|text
//   op "status" (home screen): C|mycode, S|online|unread|invites, F|nick|icon|online|game,
//     L|from|kind|text for the newest unread line. "poll" marks everything as read.
//   GET /v1/update               -> "version|size\n" of the latest Wii Store release
//   GET /v1/update/wii-store.zip -> that release's Homebrew Channel ZIP, with a Content-Length
// One Durable Object keeps everything in SQLite.

const ONLINE_MS = 30_000;
const KEEP_MESSAGES = 400;
const PLAYING_MS = 3 * 3600_000;
const REPO = "emanuelediluzio/wii-store";
const ZIP = "Wii-Store-Homebrew.zip";

// Ask github.com, not api.github.com: the API limits requests per IP address, and Workers share theirs.
async function fromGitHub() {
  const headers = { "user-agent": "wiistore-friends" };
  const r = await fetch(`https://github.com/${REPO}/releases/latest`, { headers, redirect: "manual" });
  const tag = /\/releases\/tag\/v([0-9][0-9.]*)$/.exec(r.headers.get("location") || "");
  if (!tag) throw new Error("no release: github " + r.status);
  const url = `https://github.com/${REPO}/releases/download/v${tag[1]}/${ZIP}`;
  const zip = await fetch(url, { method: "HEAD", headers });
  const size = Number(zip.headers.get("content-length"));
  if (!zip.ok || !size) throw new Error("no zip: github " + zip.status);
  return { version: tag[1], size, url };
}

// The Wii has no TLS: fetch the release from GitHub here and hand it over plain.
// If GitHub does not answer, fall back to the last release seen.
async function latest(ctx) {
  const cache = caches.default;
  const fresh = new Request("https://cache.wiistore/latest"), last = new Request("https://cache.wiistore/last-seen");
  const hit = await cache.match(fresh);
  if (hit) return hit.json();
  const keep = (key, info, age) => ctx.waitUntil(cache.put(key,
    new Response(JSON.stringify(info), { headers: { "cache-control": `max-age=${age}` } })));
  try {
    const info = await fromGitHub();
    keep(fresh, info, 600);
    keep(last, info, 30 * 86400);
    return info;
  } catch (e) {
    console.error("update check:", e.message);
    const old = await cache.match(last);
    if (!old) throw e;
    return old.json();
  }
}

async function update(path, ctx) {
  let info;
  try { info = await latest(ctx); } catch { return new Response("", { status: 503 }); }
  if (path === "/v1/update") return new Response(`${info.version}|${info.size}\n`, { headers: { "content-type": "text/plain" } });
  const cache = caches.default, key = new Request(`https://cache.wiistore/zip/${info.version}`);
  let zip = await cache.match(key);
  if (!zip) {
    const r = await fetch(info.url, { headers: { "user-agent": "wiistore-friends" } });
    if (!r.ok) return new Response("", { status: 502 });
    const body = await r.arrayBuffer();
    zip = new Response(body, { headers: { "content-type": "application/zip", "content-length": String(body.byteLength),
      "cache-control": "max-age=86400" } });
    ctx.waitUntil(cache.put(key, zip.clone()));
  }
  // Buffer it: the Wii's HTTP client needs a Content-Length, not a chunked stream.
  const body = await zip.arrayBuffer();
  return new Response(body, { headers: { "content-type": "application/zip", "content-length": String(body.byteLength) } });
}

export default {
  async fetch(req, env, ctx) {
    const url = new URL(req.url);
    if (url.pathname === "/") return new Response("Wii Store friends\n");
    if (req.method === "GET" && (url.pathname === "/v1/update" || url.pathname === "/v1/update/wii-store.zip"))
      return update(url.pathname, ctx);
    if (url.pathname !== "/v1/friends" || req.method !== "POST") return new Response("", { status: 404 });
    const body = await req.text();
    if (body.length > 1024) return new Response("", { status: 413 });
    const hub = env.HUB.get(env.HUB.idFromName("hub"));
    return hub.fetch("https://hub/", { method: "POST", body });
  },
};

const clean = (s, n) => (s || "").replace(/[|\r\n]/g, " ").trim().slice(0, n);
const validNick = (n) => /^[A-Za-z0-9]{2,16}$/.test(n);

export class Hub {
  constructor(state) {
    this.sql = state.storage.sql;
    this.sql.exec(`CREATE TABLE IF NOT EXISTS people (
        id TEXT PRIMARY KEY, code TEXT UNIQUE, nick TEXT UNIQUE COLLATE NOCASE,
        icon TEXT, bio TEXT, seen INTEGER);
      CREATE TABLE IF NOT EXISTS friends (a TEXT, b TEXT, fav INTEGER DEFAULT 0, PRIMARY KEY (a, b));
      CREATE TABLE IF NOT EXISTS messages (n INTEGER PRIMARY KEY AUTOINCREMENT,
        sender TEXT, target TEXT, kind TEXT, text TEXT, at INTEGER);`);
    // Added later: what was read, and the game being played.
    for (const col of ["read_n INTEGER DEFAULT 0", "playing TEXT DEFAULT ''", "playing_at INTEGER DEFAULT 0"]) {
      try { this.sql.exec("ALTER TABLE people ADD COLUMN " + col); } catch {}
    }
  }

  one(q, ...a) { return this.sql.exec(q, ...a).toArray()[0]; }

  newCode() {
    for (;;) {
      const n = crypto.getRandomValues(new Uint32Array(2));
      const code = String(n[0] % 10000).padStart(4, "0") + "-" + String(n[1] % 10000).padStart(4, "0")
        + "-" + String(((n[0] ^ n[1]) >>> 0) % 10000).padStart(4, "0");
      if (!this.one("SELECT 1 AS x FROM people WHERE code = ?", code)) return code;
    }
  }

  async fetch(req) {
    const f = (await req.text()).split("|");
    if (f.length < 6) return new Response("", { status: 400 });
    const [id, nickRaw, iconRaw, bioRaw, op] = f;
    const value = clean(f.slice(5).join("|"), 200);
    if (!/^[0-9a-f]{32}$/.test(id)) return new Response("", { status: 400 });
    const nick = clean(nickRaw, 16), icon = clean(iconRaw, 16), bio = clean(bioRaw, 40);
    if (!validNick(nick)) return new Response("", { status: 400 });
    const now = Date.now();

    // Profile: the secret id owns it; nicknames are unique across everyone.
    let me = this.one("SELECT * FROM people WHERE id = ?", id);
    const owner = this.one("SELECT id FROM people WHERE nick = ?", nick);
    if (owner && owner.id !== id) return new Response("", { status: 409 });
    if (!me) {
      this.sql.exec("INSERT INTO people (id, code, nick, icon, bio, seen) VALUES (?, ?, ?, ?, ?, ?)",
        id, this.newCode(), nick, icon, bio, now);
      me = this.one("SELECT * FROM people WHERE id = ?", id);
    } else {
      this.sql.exec("UPDATE people SET nick = ?, icon = ?, bio = ?, seen = ? WHERE id = ?", nick, icon, bio, now, id);
    }

    const friendIds = () => this.sql.exec(
      "SELECT b AS id FROM friends WHERE a = ?", id).toArray().map((r) => r.id);
    const post = (target, kind, text) => {
      this.sql.exec("INSERT INTO messages (sender, target, kind, text, at) VALUES (?, ?, ?, ?, ?)",
        id, target, kind, text, now);
      this.sql.exec("DELETE FROM messages WHERE n <= (SELECT MAX(n) FROM messages) - ?", KEEP_MESSAGES);
    };

    if (op === "add") {
      const other = this.one("SELECT id FROM people WHERE code = ?", value.replace(/\s/g, ""));
      if (!other || other.id === id) return new Response("", { status: 404 });
      this.sql.exec("INSERT OR IGNORE INTO friends (a, b) VALUES (?, ?), (?, ?)", id, other.id, other.id, id);
    } else if (op === "remove") {
      const other = this.one("SELECT id FROM people WHERE nick = ?", value);
      if (other) this.sql.exec("DELETE FROM friends WHERE (a = ? AND b = ?) OR (a = ? AND b = ?)", id, other.id, other.id, id);
    } else if (op === "star") {
      const other = this.one("SELECT id FROM people WHERE nick = ?", value);
      if (other) this.sql.exec("UPDATE friends SET fav = 1 - fav WHERE a = ? AND b = ?", id, other.id);
    } else if (op === "say" || op === "invite" || op === "play") {
      if (!value) return new Response("", { status: 400 });
      const m = op !== "play" && value.match(/^@([A-Za-z0-9]{2,16})\s+(.+)$/);
      if (value.startsWith("@") && !m) return new Response("", { status: 400 });
      if (m) {
        const other = this.one(
          "SELECT p.id FROM people p JOIN friends f ON f.b = p.id WHERE f.a = ? AND p.nick = ?", id, m[1]);
        if (!other) return new Response("", { status: 404 });
        post(other.id, op, m[2]);
      } else {
        post("*", op, value);
      }
      if (op === "play") this.sql.exec("UPDATE people SET playing = ?, playing_at = ? WHERE id = ?", value.slice(0, 96), now, id);
    } else if (op !== "poll" && op !== "status") {
      return new Response("", { status: 400 });
    }

    const visible = `(m.target = '*' AND m.sender IN (SELECT b FROM friends WHERE a = ?)) OR m.target = ?`;
    if (op === "status") {
      const lines = ["C|" + me.code];
      const people = this.sql.exec(
        `SELECT p.nick, p.icon, p.seen, p.playing, p.playing_at FROM friends f JOIN people p ON p.id = f.b
         WHERE f.a = ? ORDER BY f.fav DESC, p.seen DESC LIMIT 12`, id).toArray();
      const read = me.read_n || 0;
      const unread = this.one(`SELECT COUNT(*) AS n FROM messages m WHERE m.n > ? AND m.sender != ? AND m.kind != 'play'
        AND (${visible})`, read, id, id, id).n;
      const invites = this.one(`SELECT COUNT(*) AS n FROM messages m WHERE m.n > ? AND m.sender != ? AND m.kind = 'invite'
        AND (${visible})`, read, id, id, id).n;
      let online = 0;
      for (const p of people) {
        const on = now - p.seen < ONLINE_MS, game = now - p.playing_at < PLAYING_MS ? p.playing : "";
        if (on) online++;
        lines.push(["F", p.nick, p.icon, on ? 1 : 0, game].join("|"));
      }
      lines.splice(1, 0, ["S", online, unread, invites].join("|"));
      const last = this.one(`SELECT m.kind, m.text, s.nick FROM messages m JOIN people s ON s.id = m.sender
        WHERE m.n > ? AND m.sender != ? AND m.kind != 'play' AND (${visible}) ORDER BY m.n DESC LIMIT 1`, read, id, id, id);
      if (last) lines.push(["L", last.nick, last.kind, last.text].join("|"));
      return new Response(lines.join("\n") + "\n", { headers: { "content-type": "text/plain" } });
    }
    const top = this.one("SELECT MAX(n) AS n FROM messages").n || 0;
    if (op !== "play") this.sql.exec("UPDATE people SET read_n = ? WHERE id = ?", top, id);

    // Reply: my code, my friends, and the messages I can see (mine, my friends' group lines, DMs to me).
    const lines = ["C|" + me.code];
    for (const p of this.sql.exec(
      `SELECT p.nick, p.icon, p.bio, p.seen, f.fav FROM friends f JOIN people p ON p.id = f.b
       WHERE f.a = ? ORDER BY f.fav DESC, p.nick`, id)) {
      lines.push(["P", p.nick, now - p.seen < ONLINE_MS ? 1 : 0, p.fav, p.icon, p.bio].join("|"));
    }
    lines.push(["P", nick, 1, 0, icon, bio].join("|"));
    for (const p of this.sql.exec(
      `SELECT p.nick, p.playing FROM friends f JOIN people p ON p.id = f.b
       WHERE f.a = ? AND p.playing != '' AND p.playing_at > ?`, id, now - PLAYING_MS)) {
      lines.push(["G", p.nick, p.playing].join("|"));
    }
    const ids = friendIds();
    const circle = [id, ...ids];
    const marks = circle.map(() => "?").join(",");
    const rows = this.sql.exec(
      `SELECT m.kind, m.text, m.target, s.nick AS sender, t.nick AS tnick FROM messages m
       JOIN people s ON s.id = m.sender LEFT JOIN people t ON t.id = m.target
       WHERE (m.target = '*' AND m.sender IN (${marks})) OR m.target = ? OR (m.sender = ? AND m.target != '*')
       ORDER BY m.n DESC LIMIT 150`, ...circle, id, id).toArray().reverse();
    for (const r of rows) lines.push(["M", r.sender, r.target === "*" ? "" : r.tnick || "", r.kind, r.text].join("|"));
    return new Response(lines.join("\n") + "\n", { headers: { "content-type": "text/plain" } });
  }
}
