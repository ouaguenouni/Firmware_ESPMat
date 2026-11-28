const assert = require('node:assert/strict');
const {readFileSync} = require('node:fs');
const vm = require('node:vm');
const page = readFileSync('web/firmware.html','utf8');
const script = page.match(/<script>([\s\S]+?)<\/script>/)[1];
const radio = version => ({mode:'radio',version});
const transfer = percent => ({mode:'updater',message:'Téléchargement…',meter:true,percent});
const nextTurn = () => new Promise(resolve=>setImmediate(resolve));

function browser(states) {
  const nodes = {};
  const calls = [], progress = [];
  const submit = {};
  for (const [,id] of page.matchAll(/\bid="([^"]+)"/g)) {
    nodes[id] = {focus() {}, querySelector:() => submit};
  }
  Object.defineProperty(nodes.progress,'value',{set(value){progress.push(value);}});
  async function fetch(path,options={}) {
    calls.push({path,options});
    if (path==='/api/firmware') {
      assert(states.length,'unexpected firmware poll');
      const state = states.shift();
      if (state instanceof Error) throw state;
      return {ok:true,json:async()=>state};
    }
    if (path.startsWith('https://api.github.com/')) return {ok:true,json:async()=>({
      tag_name:'v1.4.0',assets:['firmware.bin','updater.bin','manifest.json'].map(name=>({name}))
    })};
    assert.equal(options.method,'POST');
    assert.equal(options.headers['X-Matrix-Control'],'1');
    return {ok:true,text:async()=>'OK'};
  }
  vm.runInNewContext(script,{
    document:{getElementById:id=>nodes[id]},fetch,URLSearchParams, setTimeout:fn=>setImmediate(fn)
  });
  return {nodes,calls,progress};
}

(async()=>{
  const initial=radio('1.3.1'), updated=radio('1.4.0');
  const {nodes,calls,progress}=browser([initial,initial,new Error('Wi-Fi'),transfer(17),transfer(68),
    {mode:'updater',message:'Vérification',meter:false,percent:100},updated]);
  await nextTurn();
  await nodes.preview.onclick();
  assert.deepEqual(calls.filter(call=>call.options.method==='POST').map(call=>call.path),['/api/firmware/preview']);
  await nodes.check.onclick();assert.equal(nodes.pair.hidden,false);
  await nodes.pair.onclick();
  assert.equal(calls.at(-1).options.body.get('version'),'1.4.0');
  assert.equal(nodes.confirm.hidden,false);
  nodes.code.value='012345';
  await nodes.confirm.onsubmit({preventDefault(){}});
  assert.equal(calls.find(call=>call.path.endsWith('/install')).options.body.get('code'),'012345');
  assert.deepEqual(progress,[17,68,100]);
  assert.equal(nodes.reading.hidden,true);
  assert.match(nodes.message.textContent,/terminée · v1.4.0/);

  const retry=browser([{...updated,themeError:'Wi-Fi interrompu.'},transfer(52),updated]);
  await nextTurn();assert.equal(retry.nodes.retry.hidden,false);
  await retry.nodes.retry.onclick();
  assert.equal(retry.calls.at(-1).options.body.get('kind'),'mire');
  assert.equal(retry.calls.at(-1).options.body.get('version'),'1.4.0');
  retry.nodes.code.value='000123';
  await retry.nodes.confirm.onsubmit({preventDefault(){}});
  assert.deepEqual(retry.progress,[52]);assert.equal(retry.nodes.retry.hidden,true);
  assert.match(retry.nodes.message.textContent,/mire est prête/);

  const resumed=browser([transfer(39),transfer(86),updated]);
  for(let n=0;n<6;n++)await nextTurn();
  assert.deepEqual(resumed.progress,[39,86]);
  assert.match(resumed.nodes.installed.textContent,/v1.4.0/);
  console.log('Firmware page passed preview, physical approval, Wi-Fi reconnect, progress and maintenance retry.');
})().catch(error=>{console.error(error);process.exitCode=1;});
