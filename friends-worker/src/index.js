// Wii Store friends: profiles with a friend code, mutual friends, group and private chat.
// Plain HTTP on purpose: the Wii has no TLS. Same line protocol as the home rooms:
//   POST /v1/friends   body: id|nick|icon|bio|op|value
//   ops: poll, say (value "@nick text" is private), invite, play, add (value = friend code), remove
//   reply lines: C|mycode   P|nick|online|fav|icon|bio   M|from|to|kind|text
// One Durable Object keeps everything in SQLite.

const ONLINE_MS = 30_000;
const KEEP_MESSAGES = 400;

export default {
  async fetch(req, env) {
    const url = new URL(req.url);
    if (url.pathname === "/") return new Response("Wii Store friends\n");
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
      const m = op === "say" && value.match(/^@([A-Za-z0-9]{2,16})\s+(.+)$/);
      if (m) {
        const other = this.one(
          "SELECT p.id FROM people p JOIN friends f ON f.b = p.id WHERE f.a = ? AND p.nick = ?", id, m[1]);
        if (!other) return new Response("", { status: 404 });
        post(other.id, "say", m[2]);
      } else {
        post("*", op, value);
      }
    } else if (op !== "poll") {
      return new Response("", { status: 400 });
    }

    // Reply: my code, my friends, and the messages I can see (mine, my friends' group lines, DMs to me).
    const lines = ["C|" + me.code];
    for (const p of this.sql.exec(
      `SELECT p.nick, p.icon, p.bio, p.seen, f.fav FROM friends f JOIN people p ON p.id = f.b
       WHERE f.a = ? ORDER BY f.fav DESC, p.nick`, id)) {
      lines.push(["P", p.nick, now - p.seen < ONLINE_MS ? 1 : 0, p.fav, p.icon, p.bio].join("|"));
    }
    lines.push(["P", nick, 1, 0, icon, bio].join("|"));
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
