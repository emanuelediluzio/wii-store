// Run with Node 24. Exercise the real Hub SQL in memory, without creating public users.
import {DatabaseSync} from "node:sqlite";
import assert from "node:assert/strict";
import {Hub} from "./src/index.js";
const db = new DatabaseSync(":memory:");
const sql = {exec(q,...args) {
  if (/^(CREATE|ALTER)/.test(q)) { db.exec(q); return []; }
  const result = db.prepare(q).all(...args);
  result.toArray = () => result;
  return result;
}};
const hub = new Hub({storage:{sql}});
const ids = new Map();
async function send(name, op="poll", value="", status=200) {
  if (!ids.has(name)) ids.set(name,crypto.randomUUID().replaceAll("-",""));
  const body=[ids.get(name),name,"Star","Ready",op,value].join("|");
  const res=await hub.fetch(new Request("https://local.test/",{method:"POST",body}));
  assert.equal(res.status,status);
  return res.text();
}
const code=(await send("Wii")).split("\n")[0].slice(2);
assert.match(code,/^\d{4}-\d{4}-\d{4}$/);
await send("Mac","add",code);
await send("Other","add",code);
await send("Wii","say","Hello everyone");
await send("Wii","invite","@Mac TEST 123");
await send("Wii","invite","@Mac",400);
await send("Wii","say","@Mac Private");
assert.match(await send("Mac","status"),/S\|1\|3\|1/);
await send("Mac","play","Example");
assert.match(await send("Mac","status"),/S\|1\|3\|1/);
assert.match(await send("Mac"),/M\|Wii\|Mac\|invite\|TEST 123/);
const third = await send("Other");
assert.match(third,/Hello everyone/);
assert.doesNotMatch(third,/Private|TEST 123/);
await send("Mac","play","Example");
assert.match(await send("Wii"),/G\|Mac\|Example/);
await send("Mac","remove","Wii");
await send("Wii","invite","@Mac Test",404);
console.log("Passed: friend codes, messages, private invites, presence and removal");
