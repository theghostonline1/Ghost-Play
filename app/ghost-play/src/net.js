// HTTP for the native interface: the host's native client (no browser), with
// a timeout, and JSON parsing kept off the caller's mind.
import {Http} from '@ps5-react/core';

// Http.request takes any object with addEventListener/removeEventListener.
class Abort {
  constructor() { this.aborted = false; this.listeners = new Set(); }
  addEventListener(_type, listener) { this.listeners.add(listener); }
  removeEventListener(_type, listener) { this.listeners.delete(listener); }
  abort() {
    if (this.aborted) return;
    this.aborted = true;
    for (const listener of [...this.listeners]) listener();
  }
}

export async function request(url, {method = 'GET', headers, body, timeoutMs = 15000, maxBytes} = {}) {
  const signal = new Abort();
  const timer = setTimeout(() => signal.abort(), timeoutMs);
  try {
    const options = {method, signal, maxBytes: maxBytes ?? 4 * 1024 * 1024};
    if (headers) options.headers = headers;
    if (body != null) options.body = typeof body === 'string' ? body : JSON.stringify(body);
    return await Http.request(url, options);
  } finally {
    clearTimeout(timer);
  }
}

export async function getJson(url, options) {
  const response = await request(url, options);
  if (!response.ok) throw new Error(`HTTP ${response.status} for ${url}`);
  return response.json();
}
