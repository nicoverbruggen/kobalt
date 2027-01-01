#pragma once

namespace kobalt::library {
// Self-contained so the browser never contacts another server. Keep the
// credential in a URL fragment until pairing, then only in this page's memory.
constexpr char transferPage[] = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Transfer Books · Kobalt</title>
<style>
:root {
  color-scheme: light dark;
  --paper: #fff; --ink: #191918; --muted: #585854; --line: #c8c8c2;
  --ground: #f7f7f4; --hatch: #deded9; --error: #a22620;
}
@media (prefers-color-scheme: dark) {
  :root {
    --paper: #1b1b1a; --ink: #f7f7f3; --muted: #c3c3bd; --line: #52524d;
    --ground: #10100f; --hatch: #272725; --error: #ffaba2;
  }
}
* {box-sizing: border-box}
[hidden] {display: none !important}
body {
  min-height: 100vh; margin: 0; padding: clamp(24px, 9vh, 112px) 18px 48px;
  background: repeating-linear-gradient(45deg, transparent 0 7px, var(--hatch) 7px 8px), var(--ground);
  color: var(--ink); font: 16px/1.45 system-ui, sans-serif;
}
main {max-width: 580px; margin: auto; background: var(--paper); border: 1.5px solid var(--ink)}
header, .line, .title, #connection, button {display: flex; align-items: center; gap: 12px}
header, .line, .title {justify-content: space-between}
header {padding: 18px 26px; border-bottom: 1px solid var(--ink)}
.brand {width: 96px; height: auto; fill: currentColor}
#connection, small, #total {font-size: 14px; color: var(--muted)}
#connection {gap: 8px}
#connection::before {
  content: ""; width: 7px; height: 7px; flex: none; border: 1.5px solid currentColor; border-radius: 50%;
}
#connection.connected::before {background: #178349; border-color: #178349}
#connection.reconnecting::before {background: #da920c; border-color: #da920c}
#connection.disconnected::before {background: #cc3934; border-color: #cc3934}
#offline {padding: 14px 20px; color: var(--error); text-align: center; border-bottom: 1px solid var(--line)}
.sent small {font-weight: 600}
.skipped small {font-style: italic}
#surface {text-align: center; padding: 38px 24px 36px}
#surface.over {outline: 2px dashed; outline-offset: -9px; background: var(--ground)}
.art {display: block; width: 204px; max-width: 85%; margin: 0 auto 22px}
h1 {font-size: clamp(26px, 5vw, 32px); line-height: 1.2; letter-spacing: -.035em; margin: 0 0 10px}
h2 {font-size: 18px; margin: 0; letter-spacing: -.02em}
p {margin: 0; color: var(--muted)}
footer, label {text-wrap: balance}
.limit::before {content: " · "}
form div {display: flex; justify-content: center; gap: 12px; margin-top: 24px; flex-wrap: wrap}
button, input {font: inherit; border-radius: 2px; min-height: 48px; color: inherit}
input {background: var(--paper); border: 1.5px solid; padding: 8px 0 8px .32em;
       width: 7em; font: bold 22px ui-monospace, monospace; letter-spacing: .32em; text-align: center}
button {border: 1.5px solid var(--ink); padding: 10px 24px; cursor: pointer; justify-content: center;
        color: var(--paper); background: var(--ink); font-weight: 600; gap: 9px}
button:disabled {opacity: .6; cursor: wait}
@media (hover: hover) {button:hover:not(:disabled) {background: var(--paper); color: var(--ink)}}
button:focus-visible, input:focus-visible {outline: 2px solid var(--ink); outline-offset: 4px}
#warning, .failed small {color: var(--error)}
#warning:not(:empty) {margin-top: 14px}
#choose {margin: 26px auto 10px; min-width: 216px}
#drag {font-size: 15px}
#surface.over #drag {color: var(--ink); font-weight: 600}
.title {padding: 16px 26px; border-top: 1px solid var(--ink); flex-wrap: wrap}
#total {font-variant-numeric: tabular-nums}
ol {list-style: none; margin: 0; padding: 0}
li {padding: 16px 26px; border-top: 1px solid var(--line)}
.info {min-width: 0; flex: 1; overflow-wrap: anywhere}
.name {display: block; font-weight: 600; unicode-bidi: isolate}
li button {padding: 4px 14px; font-size: 14px; min-height: 42px}
progress {accent-color: var(--ink); width: 100%; height: 7px; display: block; margin-top: 9px}
.sent small, strong {color: var(--ink)}
footer {border-top: 1px solid var(--line); padding: 17px 24px; text-align: center; font-size: 15px; color: var(--muted)}
#tabs {display: flex; padding: 5px 16px 0; border-bottom: 1px solid var(--line); gap: 12px}
#tabs button {flex: 1; background: transparent; color: var(--muted); border: 0; border-radius: 0;
  border-bottom: 3px solid transparent; padding: 8px; min-width: 0}
#tabs button[aria-pressed=true] {border-color: var(--ink); color: var(--ink)}
#library .title {border: none; padding-bottom: 6px}
#library .title button {min-height: 38px; font-size: 14px; padding: 4px 12px}
#search {display: block; width: calc(100% - 32px); margin: 12px auto; text-align: left;
  font: inherit; letter-spacing: normal; border-color: var(--line); padding: 10px 12px}
#libraryStatus {font-size: 14px; padding: 4px 16px 16px}
#books .line {gap: 14px}
#books small {display: block; margin-top: 2px}
#books .name, #books small {unicode-bidi: plaintext}
.cover {width: 46px; height: 66px; flex: none; display: grid; place-items: center;
  font: bold 10px system-ui; background: var(--ground); border: 1px solid var(--line);
  box-shadow: inset 3px 0 var(--line); color: var(--muted); overflow: hidden; overflow-wrap: anywhere}
.cover img {display: block; width: 100%; height: 100%; object-fit: contain; min-height: 0}
@media (max-width: 480px) {
  body {padding: 24px 12px}
  header, li, .title {padding: 15px 16px}
  .brand {width: 84px}
  #connection {font-size: 13px}
  #surface {padding: 32px 16px}
  .art {width: 170px}
  .limit {display: block}
  .limit::before {content: none}
  #choose, form div {width: 100%; max-width: 290px; margin-inline: auto}
  form div {flex-direction: column}
  form div > * {width: 100%; min-width: 0}
  .line {flex-wrap: wrap}
  .info {flex-basis: 145px}
  #books .info {flex-basis: calc(100% - 62px)}
  #books button {margin-left: 60px; flex: 1}
  #tabs {gap: 4px; padding-inline: 8px}
}
@media (pointer: coarse) {
  #drag {display: none}
  #choose {margin-bottom: 0}
}
</style>
</head>
<body>
<main>
<header>
  <!-- Outlined Instrument Serif wordmark from assets/kobalt.svg. -->
  <svg class="brand" role="img" aria-label="Kobalt" viewBox="99 133 122 44">
    <path d="M101.761 175Q100.951 175 100.951 174.406Q100.951 173.92 101.653 173.758L102.895 173.542Q104.029 173.326 104.38 172.948Q104.731 172.57 104.731 171.436V139.684Q104.731 138.55 104.38 138.172Q104.029 137.794 102.895 137.578L101.653 137.362Q100.951 137.2 100.951 136.714Q100.951 136.12 101.761 136.12H111.643Q112.453 136.12 112.453 136.768Q112.453 137.254 111.859 137.362L110.401 137.578Q109.267 137.74 108.916 138.172Q108.565 138.604 108.565 139.738V154.318Q108.565 154.858 108.889 154.966Q109.213 155.074 109.483 154.588L118.339 140.71Q120.121 137.956 118.015 137.578L116.773 137.362Q116.071 137.2 116.071 136.66Q116.071 136.12 116.827 136.12H126.007Q126.763 136.12 126.763 136.714Q126.763 137.308 126.061 137.362L125.035 137.47Q123.361 137.632 122.281 138.442Q121.201 139.252 119.851 141.358L113.749 150.916Q113.209 151.834 113.695 152.698L123.847 171.814Q124.279 172.678 124.738 173.056Q125.197 173.434 125.845 173.542L127.141 173.758Q127.789 173.812 127.789 174.406Q127.789 175 127.033 175H117.421Q116.665 175 116.665 174.406Q116.665 173.866 117.367 173.758L118.285 173.65Q120.391 173.38 119.149 171.004L111.373 156.208Q111.157 155.776 110.887 155.749Q110.617 155.722 110.347 156.154L109.213 157.936Q108.835 158.476 108.7 158.962Q108.565 159.448 108.565 160.204V171.382Q108.565 172.516 108.916 172.948Q109.267 173.38 110.401 173.542L111.859 173.758Q112.453 173.866 112.453 174.352Q112.453 175 111.643 175Z"/>
    <path d="M137.671 175.486Q134.917 175.486 132.73 173.623Q130.543 171.76 129.247 168.52Q127.951 165.28 127.951 161.284Q127.951 157.288 129.247 154.102Q130.543 150.916 132.757 149.026Q134.971 147.136 137.671 147.136Q140.425 147.136 142.612 149.026Q144.799 150.916 146.095 154.102Q147.391 157.288 147.391 161.284Q147.391 165.28 146.122 168.52Q144.853 171.76 142.639 173.623Q140.425 175.486 137.671 175.486ZM137.671 174.136Q143.287 174.136 143.287 161.284Q143.287 148.486 137.671 148.486Q132.055 148.486 132.055 161.284Q132.055 174.136 137.671 174.136Z"/>
    <path d="M159.865 175.486Q157.651 175.486 155.599 174.082Q154.411 173.272 153.439 174.514Q152.899 175.108 152.629 175.297Q152.359 175.486 152.089 175.486Q151.495 175.486 151.657 174.73Q151.873 173.488 151.981 171.544Q152.089 169.6 152.089 166.36V140.44Q152.089 139.468 151.792 139.117Q151.495 138.766 150.739 138.658L149.605 138.496Q149.011 138.388 149.011 137.848Q149.011 137.308 149.605 137.2Q151.117 136.876 152.143 136.444Q153.169 136.012 153.871 135.58Q154.735 135.04 155.167 135.04Q155.761 135.04 155.761 135.904V149.242Q155.761 149.674 156.112 149.809Q156.463 149.944 156.895 149.512Q159.217 147.136 161.971 147.136Q164.455 147.136 166.372 148.783Q168.289 150.43 169.396 153.346Q170.503 156.262 170.503 160.204Q170.503 164.686 169.099 168.142Q167.695 171.598 165.292 173.542Q162.889 175.486 159.865 175.486ZM159.757 174.136Q162.781 174.136 164.644 170.572Q166.507 167.008 166.507 160.96Q166.507 155.398 164.887 152.482Q163.267 149.566 160.297 149.566Q158.461 149.566 157.111 151.078Q155.761 152.59 155.761 155.29V168.898Q155.761 171.328 156.868 172.732Q157.975 174.136 159.757 174.136Z"/>
    <path d="M179.143 175.486Q176.875 175.486 175.417 174.055Q173.959 172.624 173.959 170.248Q173.959 167.926 175.417 165.847Q176.875 163.768 179.413 162.094Q181.951 160.42 185.191 159.394Q185.893 159.178 185.893 158.476V153.562Q185.893 150.97 185.083 149.863Q184.273 148.756 182.869 148.756Q181.519 148.756 180.412 149.971Q179.305 151.186 178.819 154.048Q178.549 155.776 177.658 156.559Q176.767 157.342 175.849 157.342Q174.337 157.342 174.337 155.83Q174.337 154.264 175.228 152.725Q176.119 151.186 177.577 149.917Q179.035 148.648 180.763 147.892Q182.491 147.136 184.219 147.136Q189.565 147.136 189.565 153.346V169.87Q189.565 172.138 190.699 172.138Q191.401 172.138 191.995 171.193Q192.589 170.248 192.589 167.98Q192.589 167.116 193.291 167.116Q193.939 167.116 193.939 168.034Q193.939 171.976 192.562 173.731Q191.185 175.486 189.457 175.486Q188.161 175.486 187.405 174.433Q186.649 173.38 186.379 171.922Q186.325 171.382 185.92 171.355Q185.515 171.328 185.137 171.868Q183.841 173.65 182.491 174.568Q181.141 175.486 179.143 175.486ZM180.601 173.002Q182.005 173.002 183.193 172.003Q184.381 171.004 185.137 169.33Q185.893 167.656 185.893 165.55V161.608Q185.893 160.582 184.759 161.014Q181.465 162.202 179.656 164.281Q177.847 166.36 177.847 169.276Q177.847 173.002 180.601 173.002Z"/>
    <path d="M195.289 175Q194.641 175 194.641 174.406Q194.641 173.866 195.235 173.758L195.991 173.65Q197.125 173.488 197.665 173.002Q198.205 172.516 198.205 171.382V140.44Q198.205 139.468 197.908 139.09Q197.611 138.712 196.855 138.658L195.613 138.496Q195.019 138.388 195.019 137.848Q195.019 137.308 195.613 137.2Q197.125 136.876 198.205 136.444Q199.285 136.012 199.987 135.58Q200.851 135.04 201.283 135.04Q201.877 135.04 201.877 135.904V171.382Q201.877 172.516 202.228 172.975Q202.579 173.434 203.713 173.596L204.955 173.758Q205.549 173.866 205.549 174.406Q205.549 175 204.901 175Z"/>
    <path d="M214.027 175.486Q212.137 175.486 210.922 174.163Q209.707 172.84 209.707 169.816V149.62Q209.707 148.972 209.059 148.972H207.493Q206.629 148.972 206.629 148.324Q206.629 147.892 207.115 147.568Q208.897 146.326 209.977 144.895Q211.057 143.464 211.867 140.98Q212.245 139.846 212.785 139.846Q213.379 139.846 213.379 140.71V146.704Q213.379 147.46 214.135 147.46H217.645Q218.509 147.46 218.509 148.216Q218.509 148.972 217.645 148.972H214.135Q213.379 148.972 213.379 149.728V169.87Q213.379 171.058 213.757 171.733Q214.135 172.408 215.161 172.408Q216.295 172.408 217.024 171.274Q217.753 170.14 217.969 167.602Q218.077 166.846 218.671 166.846Q219.319 166.846 219.319 167.656Q219.157 171.814 217.618 173.65Q216.079 175.486 214.027 175.486Z"/>
  </svg>
  <span id="connection" role="status">Local transfer</span>
</header>
<p id="offline" role="alert" hidden>Your e-reader has disconnected.</p>
<nav id="tabs" aria-label="Transfer direction" hidden>
  <button type="button" id="sendTab" aria-controls="surface" aria-pressed="true">Send books</button>
  <button type="button" id="saveTab" aria-controls="library" aria-pressed="false">Download</button>
</nav>
<section id="library" hidden>
  <div class="title"><h2>Books on your reader</h2><button type="button" id="reload">Refresh</button></div>
  <input type="search" id="search" placeholder="Search title, author, filename or format" aria-label="Search books" hidden>
  <p id="libraryStatus" role="status"></p>
  <ol id="books"></ol>
</section>
<div id="surface">
  <svg class="art" aria-hidden="true" viewBox="0 0 232 116" fill="var(--paper)" stroke="currentColor"
       stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round">
    <!-- Hardcover with a ribbon bookmark. -->
    <path d="M81 16H19Q8 16 8 27v63q0 10 11 10h62V16Z" fill="currentColor"/>
    <path d="M20 22v53m14-38h34m-29 7h24" stroke="var(--paper)" stroke-width="2"/>
    <path d="M81 82H18a8 8 0 0 0 0 16h63" stroke-width="3"/>
    <path d="M78 83q-3 7 0 14M18 90h54" stroke-width="1.5"/>
    <path d="M49 90v19l6-5 6 5V90Z" fill="currentColor" stroke-width="1.5"/>
    <path d="M96 56h39m-12-12 12 12-12 12" fill="none" stroke-width="4"/>
    <!-- Reader with Kobalt's six-bar mark. -->
    <rect x="150" y="12" width="72" height="94" rx="7" fill="currentColor"/>
    <rect x="153" y="10" width="72" height="94" rx="7"/>
    <rect x="160" y="17" width="58" height="74" rx="1" stroke-width="2"/>
    <path d="M185 97.5h8"/>
    <path d="M176 41.5h26m-26 5h26m-26 5h26m-26 5h26m-26 5h26m-26 5h19" stroke-width="3" stroke-linecap="butt"/>
  </svg>
  <h1>Transfer Books</h1>
  <noscript>Turn on JavaScript in your browser to transfer books.</noscript>
  <form id="pair" hidden>
    <label for="code">Enter the four-digit PIN shown on your reader.</label>
    <div>
      <input id="code" inputmode="numeric" autocomplete="off" placeholder="0000"
             pattern="[0-9]{4}" maxlength="4" required aria-label="PIN">
      <button id="connect" type="submit">Connect</button>
    </div>
    <p id="warning" role="alert"></p>
  </form>
  <section id="transfer" hidden>
    <p>DRM-free books · EPUB, KEPUB and more<span class="limit">Up to 200 MB each</span></p>
    <input id="files" type="file" multiple hidden data-extensions="@EXTENSIONS@" accept="@EXTENSIONS@,.zip,application/zip,application/epub+zip,application/x-kobo-epub+zip,application/x-fictionbook+xml,text/markdown,text/x-markdown,text/plain">
    <button id="choose" type="button">
      <svg aria-hidden="true" width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><path d="M12 5v14M5 12h14"/></svg>
      Choose books
    </button>
    <p id="drag">or drop books here</p>
  </section>
</div>
<section id="queue" hidden>
  <div class="title"><h2>Transfers</h2><span id="total" role="status"></span></div>
  <ol id="list"></ol>
</section>
<footer id="hint" hidden>Keep this page open while sending books.<br>Then tap <strong>Done</strong> on your reader.</footer>
</main>
<script>
'use strict';
const byId = id => document.getElementById(id);
const form = byId('pair'), code = byId('code'), connect = byId('connect');
const connection = byId('connection'), warning = byId('warning');
const drop = byId('surface'), files = byId('files'), list = byId('list');
const lost = 'Check that your reader is still on the transfer screen and on the same Wi-Fi network.';
let token = '', online = false, missedAt = 0;
function setConnection(state) {
  online = state === 'connected';
  connection.className = state;
  connection.textContent = online ? 'Connected' : state === 'reconnecting' ? 'Reconnecting…' : 'Disconnected';
  byId('offline').hidden = state !== 'disconnected';
  byId('choose').disabled = files.disabled = !online;
  list.querySelectorAll('button').forEach(button => button.disabled = !online);
  if (!online) {
    drop.classList.remove('over');
    setDownloads(false);
  }
  else run();
}
function missed() {
  if (!missedAt) missedAt = Date.now();
  setConnection(Date.now() - missedAt < 6500 ? 'reconnecting' : 'disconnected');
}
async function heartbeat() {
  const controller = new AbortController();
  const timeout = setTimeout(() => controller.abort(), 3500);
  try {
    const response = await fetch('/status', {method: 'POST', cache: 'no-store',
      headers: {Authorization: 'Bearer ' + token}, signal: controller.signal});
    const status = await response.text();
    if (!response.ok || !['downloads', 'connected'].includes(status)) throw Error();
    missedAt = 0;
    setConnection('connected');
    setDownloads(status === 'downloads');
  } catch {
    missed();
  } finally {
    clearTimeout(timeout);
    setTimeout(heartbeat, online ? 3500 : 1500);
  }
}
async function pair(secret) {
  warning.textContent = '';
  connect.disabled = true;
  connection.textContent = 'Connecting…';
  try {
    const headers = secret ? {Authorization: 'Bearer ' + secret} : {'X-Kobalt-Code': code.value};
    const response = await fetch('/pair', {method: 'POST', headers, cache: 'no-store'});
    const answer = await response.text();
    if (!response.ok || !/^[0-9a-f]{32}$/.test(answer)) {
      warning.textContent = response.ok ? lost : answer;
      return;
    }
    token = answer;
    code.value = '';
    setConnection('connected');
    byId('tabs').hidden = false;
    heartbeat();
    byId('transfer').hidden = false;
    byId('hint').hidden = false;
  } catch {
    warning.textContent = lost;
  } finally {
    connect.disabled = false;
    form.hidden = !!token;
    if (!token) connection.textContent = 'Local transfer';
  }
}
form.onsubmit = event => {
  event.preventDefault();
  pair('');
};
const pending = [];
let busy = false, sent = 0, skipped = 0, bytes = 0;
const size = n => n < 100000 ? Math.ceil(n / 1000) + ' KB' : (n / 1000000).toFixed(1) + ' MB';
function updateTotal() {
  const failed = list.getElementsByClassName('failed').length;
  const pendingCount = list.childElementCount - sent - skipped - failed;
  byId('total').textContent = sent + ' sent' + (skipped ? ' · ' + skipped + ' skipped' : '') +
    (failed ? ' · ' + failed + ' failed' : '') +
    (pendingCount ? ' · ' + pendingCount + ' remaining' : '') + ' · ' + size(bytes);
}
function enqueue(file) {
  const item = document.createElement('li');
  item.innerHTML = '<div class="line"><div class="info"><span class="name"></span><small></small></div>' +
                   '<button hidden type="button">Retry</button></div><progress hidden max="100" aria-label="Upload progress"></progress>';
  const name = item.querySelector('.name'), status = item.querySelector('small');
  const retry = item.querySelector('button'), bar = item.querySelector('progress');
  name.textContent = file.name;
  list.appendChild(item);
  byId('queue').hidden = false;
  function fail(message, canRetry) {
    item.className = 'failed';
    status.textContent = 'Failed · ' + message;
    retry.disabled = !online;
    retry.hidden = !canRetry;
    updateTotal();
  }
  if (!file.size || file.size > 200000000) return fail('Choose a book between 1 byte and 200 MB.');
  const lower = file.name.toLowerCase();
  if (lower.startsWith('.') || lower.endsWith('.txt.epub') ||
      !files.dataset.extensions.split(',').some(suffix => lower.endsWith(suffix)))
    return fail('Choose a supported book format.');
  // Retrying a lost reply must identify the same queue item.
  const uploadId = Array.from(crypto.getRandomValues(new Uint8Array(16)),
                              n => n.toString(16).padStart(2, '0')).join('');
  function queue() {
    item.className = '';
    retry.hidden = true;
    status.textContent = size(file.size) + ' · Waiting';
    pending.push(upload);
    updateTotal();
    run();
  }
  function upload() {
    const xhr = new XMLHttpRequest();
    xhr.open('POST', '/upload');
    xhr.setRequestHeader('Authorization', 'Bearer ' + token);
    xhr.setRequestHeader('X-Kobalt-Upload', uploadId);
    xhr.setRequestHeader('X-Kobalt-Name', encodeURIComponent(file.name));
    bar.value = 0;
    bar.hidden = false;
    status.textContent = 'Sending…';
    xhr.upload.onprogress = event => {
      if (!event.lengthComputable) return;
      bar.value = Math.floor(event.loaded * 100 / event.total);
      status.textContent = bar.value === 100 ? 'Checking book…' : size(file.size) + ' · ' + bar.value + '%';
    };
    xhr.onload = () => {
      if (xhr.status === 200) {
        item.className = 'skipped';
        status.textContent = 'Already sent · Duplicate skipped';
        retry.onclick = null;
        skipped++;
        updateTotal();
        return;
      }
      if (xhr.status !== 201) {
        fail(xhr.responseText || lost, ![400, 413, 422].includes(xhr.status));
        return;
      }
      name.textContent = xhr.responseText;
      item.className = 'sent';
      status.textContent = '✓ Sent · ' + size(file.size);
      retry.onclick = null;
      sent++;
      bytes += file.size;
      updateTotal();
    };
    xhr.onerror = () => { missed(); fail(lost, true); };
    xhr.onloadend = () => {
      bar.hidden = true;
      busy = false;
      run();
    };
    xhr.send(file);
  }
  retry.onclick = queue;
  queue();
}
function run() {
  if (!online || busy || !pending.length) return;
  busy = true;
  pending.shift()();
}
byId('choose').onclick = () => files.click();
files.onchange = () => {
  if (online) Array.from(files.files).forEach(enqueue);
  files.value = '';
};
document.ondragover = event => {
  event.preventDefault();
  if (online && !drop.hidden) drop.classList.add('over');
};
document.ondragleave = event => {
  if (!event.relatedTarget) drop.classList.remove('over');
};
document.ondrop = event => {
  event.preventDefault();
  drop.classList.remove('over');
  if (online && !drop.hidden) Array.from(event.dataTransfer.files).forEach(enqueue);
};
const shelf = byId('library'), books = byId('books'), search = byId('search');
const shelfStatus = byId('libraryStatus'), reload = byId('reload');
let allowed = false, generation = 0, observer, loading = 0;
const covers = [];
function setDownloads(enabled) {
  if (allowed === enabled) return;
  allowed = enabled;
  if (!shelf.hidden) refreshBooks();
}
function selectTab(save) {
  byId('sendTab').setAttribute('aria-pressed', String(!save));
  byId('saveTab').setAttribute('aria-pressed', String(save));
  shelf.hidden = !save;
  drop.hidden = byId('hint').hidden = save;
  byId('queue').hidden = save || !list.childElementCount;
  refreshBooks();
}
byId('sendTab').onclick = () => selectTab(false);
byId('saveTab').onclick = () => selectTab(true);
function getBook(route, name) {
  const headers = {Authorization: 'Bearer ' + token};
  if (name) headers['X-Kobalt-Name'] = encodeURIComponent(name);
  return fetch('/' + route, {method: 'POST', headers, cache: 'no-store'});
}
function loadCovers() {
  while (online && allowed && loading < 2 && covers.length) {
    const icon = covers.shift();
    if (!icon.isConnected || icon.closest('li').hidden) continue;
    loading++;
    getBook('thumbnail', icon.dataset.name).then(async response => {
      if (!response.ok || !icon.isConnected) return;
      const image = new Image();
      image.alt = '';
      image.onload = image.onerror = event => {
        URL.revokeObjectURL(image.src);
        if (event.type === 'load' && icon.isConnected) {
          icon.textContent = '';
          icon.appendChild(image);
        }
      };
      image.src = URL.createObjectURL(await response.blob());
    }).catch(() => {}).finally(() => { loading--; loadCovers(); });
  }
}
function filterBooks() {
  const term = search.value.toLocaleLowerCase().trim();
  let count = 0;
  for (const item of books.children) {
    item.hidden = !item.dataset.search.includes(term);
    if (!item.hidden) count++;
  }
  shelfStatus.textContent = count ? count + (count === 1 ? ' book' : ' books') + ' in the transfer folder'
    : term ? 'No matching books.' : 'No books in this folder yet.';
}
search.oninput = filterBooks;
function addBook(book) {
  const item = document.createElement('li');
  item.className = 'line';
  item.innerHTML = '<div class="cover" aria-hidden="true"></div><div class="info"><span class="name"></span>' +
    '<small class="author"></small><small class="filename"></small><small class="format"></small>' +
    '<small role="status"></small></div><button type="button">Save copy</button>';
  item.dataset.search = [book.name, book.title, book.author, book.format].join(' ').toLocaleLowerCase();
  const icon = item.querySelector('.cover');
  icon.textContent = book.format.split('.')[0];
  icon.dataset.name = book.name;
  item.querySelector('.name').textContent = book.title || book.name;
  item.querySelector('.author').textContent = book.author;
  if (book.title && book.name !== book.title) item.querySelector('.filename').textContent = book.name;
  item.querySelector('.format').textContent = book.format + ' · ' + size(book.size);
  const button = item.querySelector('button'), result = item.querySelector('[role=status]');
  button.setAttribute('aria-label', 'Save copy of ' + book.name);
  button.onclick = async () => {
    if (!online || !allowed) return;
    button.disabled = true;
    result.textContent = 'Downloading…';
    try {
      const response = await getBook('download', book.name);
      if (!response.ok) throw Error();
      const blob = await response.blob();
      if (!online || !allowed || blob.size !== book.size) throw Error();
      const link = document.createElement('a');
      link.download = book.name;
      link.href = URL.createObjectURL(blob);
      document.body.appendChild(link);
      link.click();
      link.remove();
      setTimeout(() => URL.revokeObjectURL(link.href), 60000);
      result.textContent = 'Copy sent to your browser.';
    } catch {
      result.textContent = 'Download failed. Refresh the list and try again.';
    } finally { button.disabled = !online || !allowed; }
  };
  books.appendChild(item);
  if (observer && book.thumbnail) observer.observe(icon);
}
async function refreshBooks() {
  const current = ++generation;
  if (observer) observer.disconnect();
  covers.length = 0;
  books.textContent = '';
  search.hidden = true;
  reload.disabled = !allowed || !online;
  if (shelf.hidden) return;
  if (!allowed || !online) {
    shelfStatus.textContent = online ? 'On your reader, turn on “Allow downloads for this session”.'
                                    : 'Waiting for your reader…';
    return;
  }
  shelfStatus.textContent = 'Looking for books…';
  reload.disabled = true;
  try {
    const response = await getBook('books');
    if (!response.ok) throw Error();
    const rows = await response.json();
    if (generation !== current) return;
    if ('IntersectionObserver' in window) {
      observer = new IntersectionObserver(entries => {
        for (const entry of entries) if (entry.isIntersecting) {
          observer.unobserve(entry.target);
          covers.push(entry.target);
        }
        loadCovers();
      }, {rootMargin: '220px'});
    }
    rows.sort((a, b) => (a.title || a.name).localeCompare(b.title || b.name));
    rows.forEach(addBook);
    search.hidden = !rows.length;
    filterBooks();
  } catch {
    if (current === generation) shelfStatus.textContent = 'Could not load books. Check the reader and refresh.';
  } finally { if (current === generation) reload.disabled = !online || !allowed; }
}
reload.onclick = refreshBooks;
if (/^#[0-9a-f]{32}$/.test(location.hash)) {
  const secret = location.hash.slice(1);
  history.replaceState(null, '', '/');
  pair(secret);
} else {
  form.hidden = false;
}
</script>
</body>
</html>
)HTML";
} // namespace kobalt::library
