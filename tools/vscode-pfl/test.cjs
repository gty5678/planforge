const assert = require('node:assert/strict');
const fs = require('node:fs');
const root = process.env.VSC_MODULES ? process.env.VSC_MODULES + '/' : '';
const tm = require(root+'vscode-textmate');
const onig = require(root+'vscode-oniguruma');
const config = require('./package.json').contributes;
async function test() {
  assert.deepEqual(config.languages[0].extensions,['.pfl']);
  assert.equal(require(config.languages[0].configuration).comments.lineComment,'#');
  await onig.loadWASM(fs.readFileSync(require.resolve(root+'vscode-oniguruma/release/onig.wasm')));
  const registry = new tm.Registry({onigLib:Promise.resolve(onig),
    loadGrammar:async () => require(config.grammars[0].path)});
  const grammar = await registry.loadGrammar('source.pfl');
  const tokens = line => grammar.tokenizeLine(line,tm.INITIAL).tokens.map(t=>[line.slice(t.startIndex,t.endIndex),t.scopes.at(-1)]);
  for(const file of ['minimal.pfl','native.pfl']){
    const lines=fs.readFileSync(__dirname+'/../../examples/'+file,'utf8').split('\n');
    assert(lines.flatMap(tokens).some(([v,s])=>v==='[TASKS]' && s==='entity.name.section.pfl'));
  }
  const row=tokens('T10 name="中文 # \\"T1\\"" # EV1');
  for(const [value,scope] of [['T10','variable.other.entity'],['name','variable.other.property'],
      ['中文 # ','string.quoted.double'],['\\"','constant.character.escape'],['# EV1','comment.line.number-sign']])
    assert(row.some(([v,s])=>value===v && s===scope+'.pfl'),JSON.stringify(row));
  assert(tokens('T1 -> EV2').some(([v,s])=>v==='->' && s==='keyword.operator.pfl'));
  console.log('PFL TextMate tests passed');
}
test().catch(error=>{console.error(error);process.exitCode=1});
