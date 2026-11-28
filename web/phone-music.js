const phoneMusicRate = 22050, phoneBlockSamples = 249, phoneBlockBytes = 128;
const imaSteps = [7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,
  34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,
  230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,
  1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,
  4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,
  15289,16818,18500,20350,22385,24623,27086,29794,32767];
const imaChange = [-1,-1,-1,-1,2,4,6,8];

function encodePhoneBlocks(channels, first, count) {
  const bytes = new Uint8Array(count * phoneBlockBytes);
  function sample(at) {
    let value = 0;
    for (const channel of channels) value += channel[at];
    return Math.round(Math.max(-32768, Math.min(32767, value * 32768 / channels.length)));
  }
  for (let block = 0; block < count; ++block) {
    const start = (first + block) * phoneBlockSamples, offset = block * phoneBlockBytes;
    const length = Math.min(phoneBlockSamples, channels[0].length - start);
    let predictor = sample(start), index = 0;
    const firstStep = length > 1 ? Math.abs(sample(start + 1) - predictor) : 0;
    while (index < 88 && imaSteps[index] < firstStep) ++index;
    bytes[offset] = predictor; bytes[offset + 1] = predictor >> 8; bytes[offset + 2] = index;
    for (let i = 1; i < length; ++i) {
      const delta = sample(start + i) - predictor, step = imaSteps[index];
      let left = Math.abs(delta), code = delta < 0 ? 8 : 0, difference = step >> 3;
      if (left >= step) { code |= 4; left -= step; difference += step; }
      if (left >= (step >> 1)) { code |= 2; left -= step >> 1; difference += step >> 1; }
      if (left >= (step >> 2)) { code |= 1; difference += step >> 2; }
      predictor = Math.max(-32768, Math.min(32767, predictor + ((code & 8) ? -difference : difference)));
      index = Math.max(0, Math.min(88, index + imaChange[code & 7]));
      const nibble = i - 1;
      bytes[offset + 4 + (nibble >> 1)] |= code << (4 * (nibble % 2));
    }
  }
  return bytes;
}

let phoneFileSession = null, fileMessage = '';
const fileWait = ms => new Promise(resolve => setTimeout(resolve, ms));
function updateFileControls(state, online, busy) {
  const running = !!phoneFileSession;
  $('musicFile').disabled = running;
  $('filePlay').textContent = running ? 'Stop file' : 'Play on speaker';
  $('filePlay').disabled = running ? phoneFileSession.cancelled :
    (!online || busy || !state.connected || state.playing || !$('musicFile').files?.length);
  $('fileDemo').disabled = running || !online || busy || !state.connected || state.playing;
  $('fileStatus').textContent = fileMessage || (state.file ? 'The panel is playing a file.' :
    state.connected ? 'Ready to play on ' + (state.name || 'the speaker') + '.' :
    'Connect your Bluetooth speaker under Panel output.');
}
function showFileMessage(message) {
  fileMessage = message;
  updateFileControls(speakerState, speakerOnline, speakerBusy);
}
async function sendFileRequest(session, path, options) {
  for (let attempt = 0; ; ++attempt) {
    if (session.cancelled) throw Error('File stopped.');
    try { return await request('/api/speaker/file' + path, options); }
    catch (error) {
      if (attempt >= 2 || session.cancelled) throw error;
      await fileWait(200 * (attempt + 1));
    }
  }
}
async function uploadPhoneChunk(session, state, blob) {
  const address = new URL(window.location.href);
  address.port = String(state.port); address.pathname = '/file/' + session.id + '/' + state.next;
  address.search = ''; address.hash = '';
  const controller = new AbortController();
  session.upload = controller;
  const timeout = setTimeout(() => controller.abort(), 4500);
  const begin = state.next * phoneBlockBytes;
  // A phone can fill the ESP32's entire TCP receive window in one burst.
  // Limit outstanding audio and use its acknowledgement for progress.
  const end = Math.min(blob.size, begin + 20 * phoneBlockBytes);
  try {
    const response = await fetch(address.href, {method:'POST', credentials:'omit', referrerPolicy:'no-referrer',
      signal:controller.signal, body:blob.slice(begin, end, 'text/plain')});
    if (!response.ok) throw Error('Audio packet interrupted.');
    const ack = await response.json();
    if (ack.id !== session.id || ack.next !== end / phoneBlockBytes) throw Error('Audio packet unconfirmed.');
    return ack;
  } finally { clearTimeout(timeout); session.upload = null; }
}
function readTestSong(session) {
  return withDeviceRequest(async () => {
    if (session.cancelled) throw Error('File stopped.');
    const controller = new AbortController();
    session.download = controller;
    const timeout = setTimeout(() => controller.abort(), 45000);
    try {
      const result = await fetch('/demo/summer-park.wav', {signal:controller.signal, credentials:'same-origin'});
      if (!result.ok) throw Error('Could not load the test song.');
      return await result.arrayBuffer();
    } finally { clearTimeout(timeout); session.download = null; }
  });
}
async function playPhoneFile(useTestSong = false) {
  if (phoneFileSession) {
    const session = phoneFileSession;
    session.cancelled = true;
    session.download?.abort();
    session.upload?.abort();
    showFileMessage('Stopping file…');
    if (session.started) {
      try { await request('/api/speaker/file/stop?id=' + session.id, {method:'POST'}); }
      catch (error) { showFileMessage(error.message); }
    }
    return;
  }
  const file = $('musicFile').files?.[0];
  if (!useTestSong && !file) return;
  const name = useTestSong ? 'Summer Park' : file.name;
  const session = {id:crypto.getRandomValues(new Uint32Array(1))[0] || 1, started:false, cancelled:false};
  phoneFileSession = session;
  try {
    showFileMessage('Opening ' + name + '…');
    const Context = window.OfflineAudioContext || window.webkitOfflineAudioContext;
    if (!Context) throw Error('This browser cannot decode audio files.');
    let audio;
    const source = useTestSong ? await readTestSong(session) : await file.arrayBuffer();
    try { audio = await new Context(1, 1, phoneMusicRate).decodeAudioData(source); }
    catch { throw Error('This browser could not read the file. Try an MP3 or WAV.'); }
    if (audio.sampleRate !== phoneMusicRate || !audio.length) throw Error('The browser could not prepare the audio.');
    const channels = Array.from({length:audio.numberOfChannels}, (_, i) => audio.getChannelData(i));
    const total = audio.length, blocks = Math.ceil(total / phoneBlockSamples);
    const encoded = [];
    for (let first = 0; first < blocks; first += 256) {
      if (session.cancelled) return;
      encoded.push(encodePhoneBlocks(channels, first, Math.min(256, blocks - first)));
      if (first + 256 < blocks) await fileWait(0);
    }
    const blob = new Blob(encoded);
    audio = null; channels.length = 0; encoded.length = 0;
    if (session.cancelled) return;
    session.started = true;
    let state = await sendFileRequest(session, '/start?id=' + session.id + '&samples=' + total, {method:'POST'});
    renderSpeakerStatus({...speakerState, playing:true, file:true, spectrum:true});
    let retries = 0;
    while (!session.cancelled && !state.cancelled && state.played < total) {
      if (state.meter) {
        const values = Array.from(state.meter, c => c.charCodeAt(0) - 48);
        speakerState.visualizer = state.visualizer;
        if (state.visualizer === 'scope') speakerState.waveform = values;
        else {
          speakerState.bands = values;
          if (state.visualizer === 'waterfall') speakerState.history = values.map(n => Math.min(15, (n+1)>>1).toString(16)).join('') + (speakerState.history || '').slice(0,496);
        }
        renderMeter(speakerState);
      }
      showFileMessage(name + ' · ' + demoTime(state.played * 1000 / phoneMusicRate) +
        ' / ' + demoTime(total * 1000 / phoneMusicRate));
      if (state.next < blocks) {
        const first = state.next;
        try { state = await uploadPhoneChunk(session, state, blob); retries = 0; }
        catch (error) {
          if (session.cancelled) break;
          // Recover even if the panel consumed the packet but its reply was lost.
          state = await sendFileRequest(session, '?id=' + session.id);
          retries = state.next > first ? 0 : retries + 1;
          if (retries >= 5) throw Error('Audio transfer interrupted. Reopen the controller on the panel’s Wi-Fi.');
          if (retries) await fileWait(200);
        }
      } else {
        await fileWait(450);
        state = await sendFileRequest(session, '?id=' + session.id);
      }
    }
    showFileMessage(session.cancelled ? 'File stopped.' : state.cancelled ?
      'The panel stopped playback. Check Wi-Fi and the speaker connection.' : 'Finished ' + name + '.');
  } catch (error) {
    showFileMessage(session.cancelled ? 'File stopped.' : error.message);
    if (session.started && !session.cancelled) {
      try { await request('/api/speaker/file/stop?id=' + session.id, {method:'POST'}); } catch {}
    }
  } finally {
    session.upload?.abort();
    if (phoneFileSession === session) phoneFileSession = null;
    if (session.cancelled) fileMessage = 'File stopped.';
    updateFileControls(speakerState, speakerOnline, speakerBusy);
    await refreshSpeakerStatus();
  }
}
$('musicFile').onchange = () => showFileMessage('');
$('filePlay').onclick = () => playPhoneFile();
$('fileDemo').onclick = () => playPhoneFile(true);
