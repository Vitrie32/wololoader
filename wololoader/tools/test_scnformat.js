// Round-trip test for scriptorium/ui/scnformat.js on the game's own scenarios and campaigns.
// Usage: node tools/test_scnformat.js "<game dir>"   (reads only; writes nothing)
// Checks per scenario: header and body parse to the end, body re-serializes to the same bytes,
// header re-serializes to the same bytes, and a written file reads back to the same body.
// Campaigns: the table re-serializes to the same bytes and every embedded scenario passes the same checks.
'use strict';
const fs = require('fs'), path = require('path');
const F = require('../scriptorium/ui/scnformat.js');
const game = process.argv[2];
if (!game) { console.error('usage: node tools/test_scnformat.js <game dir>'); process.exit(2); }
const eq = (a, b) => a.length === b.length && Buffer.compare(Buffer.from(a), Buffer.from(b)) === 0;
let ok = 0, bad = 0;
async function checkScenario(name, u8) {
  try {
    const { header, end } = F.parseHeader(u8);
    if (!eq(F.writeHeader(header), u8.subarray(0, end))) throw new Error('header differs');
    const raw = await F.inflateRaw(u8.subarray(end));
    const body = F.parseBody(raw);
    if (!eq(F.writeBody(body), raw)) throw new Error('body differs');
    const again = await F.readFile(await F.writeFile({ header, body }));
    if (!eq(F.writeBody(again.body), raw)) throw new Error('written file reads back differently');
    ok++;
    return body;
  } catch (e) { bad++; console.log('FAIL', name, e.message); }
}
function walk(d, out) {
  for (const f of fs.readdirSync(d, { withFileTypes: true })) {
    const p = path.join(d, f.name);
    if (f.isDirectory()) walk(p, out); else out.push(p);
  }
  return out;
}
(async () => {
  const files = walk(path.join(game, 'resources'), []);
  for (const f of files.filter((f) => /\.(scx|scx2|aoe2scenario)$/i.test(f))) await checkScenario(path.basename(f), new Uint8Array(fs.readFileSync(f)));
  for (const f of files.filter((f) => /\.aoe2campaign$/i.test(f))) {
    const u8 = new Uint8Array(fs.readFileSync(f));
    const C = F.readCampaign(u8);
    const w = F.writeCampaign({ deps: C.deps, name: C.name, entries: C.entries });
    if (!eq(w, u8)) { bad++; console.log('FAIL campaign', path.basename(f), 'rewrite differs'); } else ok++;
    for (const e of C.entries) await checkScenario(path.basename(f) + ':' + F.text(e.file), e.data);
  }
  console.log(`${ok} ok, ${bad} failed`);
  process.exit(bad ? 1 : 0);
})();
