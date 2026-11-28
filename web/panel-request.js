const $ = id => document.getElementById(id);
let deviceRequests=Promise.resolve();
function withDeviceRequest(work) {
  const pending=deviceRequests.then(work);deviceRequests=pending.catch(()=>{});return pending;
}
function request(path, options = {}) {
  return withDeviceRequest(()=>performRequest(path,options));
}
async function performRequest(path, options = {}) {
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), 8000);
  try {
    const response = await fetch(path, {...options, signal:controller.signal, cache:'no-store',
      headers:{'X-Matrix-Control':'1', ...(options.headers || {})}});
    const data = await response.json();
    if (!response.ok) throw new Error(data.error || `Request failed (${response.status})`);
    return data;
  } catch (error) {
    if (error.name === 'AbortError') throw new Error('The ESP32 did not respond. Check your Wi-Fi connection.');
    throw error;
  } finally { clearTimeout(timer); }
}
