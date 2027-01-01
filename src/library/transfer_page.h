#pragma once

namespace kobalt::library {
// Self-contained so the browser never contacts another server. Keep the
// credential in a URL fragment until pairing, then only in this page's memory.
constexpr char transferPage[] = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Wi-Fi Transfer · Kobalt</title>
<style>
@font-face {font-family: Plex; src: url(/transfer/IBMPlexSans-Regular.ttf); font-display: swap}
@font-face {font-family: Plex; font-weight: 500 700; src: url(/transfer/IBMPlexSans-Medium.ttf); font-display: swap}
@font-face {font-family: PlexMono; font-weight: 500; src: url(/transfer/IBMPlexMono-Medium.ttf); font-display: swap}
@font-face {font-family: Instrument; src: url(/transfer/InstrumentSerif-Regular.ttf); font-display: swap}
:root {
  color-scheme: light dark;
  --ink: #21221f; --muted: #666760; --paper: #fffefa; --ground: #f4f3ee;
  --line: #deded6; --hatch: #eaeae3; --error: #a22620;
}
@media (prefers-color-scheme: dark) {
  :root {
    --ink: #f4f2e9; --muted: #bcbdb3; --paper: #20211e; --ground: #151613;
    --line: #41423d; --hatch: #373832; --error: #ffaba2;
  }
}
* {box-sizing: border-box}
[hidden] {display: none !important}
body {
  margin: 0; padding: clamp(20px,7vh,72px) 20px 46px; background: var(--ground);
  color: var(--ink); font: 16px/1.5 Plex, sans-serif;
}
main, header {width: 100%; margin: auto; max-width: 820px}
main {
  background: var(--paper); border: 1px solid var(--line); border-radius: 18px;
  box-shadow: 0 6px 24px #24251506, 0 1px 3px #201d1305; overflow: clip;
}
header {
  display: grid; grid-template-columns: 1fr auto 1fr; align-items: center;
  padding: 0 2px 22px;
}
header img {display: block; height: 24px; margin-block: 8px}
.product {font-weight: 500; font-size: 17px; line-height: 1.3; letter-spacing: -.25px}
.line, .title, #connection, button {display: flex; align-items: center; gap: 10px}
.line, .title {justify-content: space-between}
small, #total {font-size: 14px; color: var(--muted)}
#connection {
  justify-self: end; font: 500 12px/1.3 PlexMono, monospace;
  text-transform: uppercase; letter-spacing: .085em; white-space: nowrap;
}
#connection.ended, #connection:not([class]) {color: var(--muted)}
#connection::before {
  content: ""; width: 7px; height: 7px; flex: none; border: 1px solid currentColor; border-radius: 50%;
}
#connection.connected::before {background: #318359; border-color: #318359; box-shadow: 0 0 0 4px #31835916}
#connection.reconnecting::before {background: #da920c; border-color: #da920c}
#connection.disconnected::before {background: #cc3934; border-color: #cc3934}
#connection.ended::before {background: var(--line); border-color: var(--muted)}
#ended {text-align: center; padding: 76px 20px}
#ended svg {display: block; margin: 0 auto 24px; width: 85px; height: auto}
#ended .ribbon {fill: #dc7049}
#ended h1 {margin-bottom: 20px}
#ended p {max-width: 42ch; margin: 8px auto 0; text-wrap: balance}
#offline {padding: 14px 20px; color: var(--error); text-align: center; border-bottom: 1px solid var(--line)}
#surface {text-align: center; padding: 44px 20px 36px}
#surface.over {outline: 2px dashed var(--muted); outline-offset: -10px; background: var(--ground)}
.art {display: block; width: 252px; max-width: 84%; margin: 0 auto 20px}
h1 {font: 400 clamp(38px,5vw,50px)/1.08 Instrument,serif; letter-spacing: -.025em; margin: 0 0 12px; text-wrap: balance}
h2 {font-size: 18px; margin: 0; letter-spacing: -.02em}
p {margin: 0; color: var(--muted)}
strong {font-weight: 500}
footer, label {text-wrap: balance}
footer strong {white-space: nowrap}
#pair label {display: block; color: var(--muted)}
#pair > div {display: flex; justify-content: center; align-items: center; gap: 16px; margin-top: 24px}
.pinGroup {display: grid; grid-template-columns: repeat(4,1fr); gap: 8px; position: relative; width: 192px}
.pinGroup > span {
  display: grid; place-items: center; height: 54px; font-size: 27px; font-variant-numeric: tabular-nums;
  border: 2px solid var(--muted); border-color: color-mix(in srgb,var(--ink) 38%,var(--paper)); border-radius: 8px;
}
.pinGroup > span.current {border-color: var(--ink); background: var(--ground)}
#code {position: absolute; inset: 0; width: 100%; height: 100%; padding: 0; cursor: text; opacity: 0}
button, input {font: inherit; color: inherit; border-radius: 2px; min-height: 48px}
button {
  border: 1.5px solid var(--ink); padding: 10px 24px; cursor: pointer; justify-content: center;
  color: var(--paper); background: var(--ink); font-weight: 500;
}
button:disabled {opacity: .6; cursor: wait}
button:focus-visible, input:focus-visible {outline: 2px solid var(--ink); outline-offset: 4px}
#warning, .failed small {color: var(--error)}
#warning:not(:empty) {margin-top: 14px}
#choose, #connect {padding: 12px 24px; border-radius: 9px; min-height: 50px}
#connect {min-height: 54px}
#choose {margin: 24px auto 6px}
#choose:hover, #connect:hover {opacity: .85}
#drag {font-size: 15px; line-height: 1.55; max-width: 50ch; margin: auto; text-wrap: balance}
#tabs {display: flex; padding: 0 32px; border-bottom: 1px solid var(--line); gap: 28px}
#tabs button {
  flex: 1; background: transparent; color: var(--muted); border: 0; border-radius: 0;
  border-bottom: 2px solid transparent; padding: 0 5px; min-width: 0; min-height: 64px; letter-spacing: -.2px;
}
#tabs button[aria-pressed=true] {border-color: var(--ink); color: var(--ink)}
#tabs button:hover {background: var(--ground); color: var(--ink)}
footer {border-top: 1px solid var(--line); padding: 19px 16px 21px; text-align: center; font-size: 14px; color: var(--muted)}
.sent small {font-weight: 500}
.skipped small {font-style: italic}
.title {padding: 16px 26px; border-top: 1px solid var(--line); flex-wrap: wrap}
#total {font-variant-numeric: tabular-nums}
ol {list-style: none; margin: 0; padding: 0}
li {padding: 16px 26px; border-top: 1px solid var(--line)}
.info {min-width: 0; flex: 1; overflow-wrap: anywhere}
.name {display: block; font-weight: 600; unicode-bidi: isolate}
li button {padding: 4px 14px; font-size: 14px; min-height: 42px}
progress {accent-color: var(--ink); width: 100%; height: 7px; display: block; margin-top: 9px}
.sent small, strong {color: var(--ink)}
@media (max-width: 680px) {
  body {padding: 24px 12px}
  main {border-radius: 14px}
  header img {height: 18px; margin-block: 6px}
  .product {font-size: 14px}
  #connection {font-size: 10px; letter-spacing: .045em; gap: 7px}
  #connection::before {width: 6px; height: 6px}
  #tabs {padding: 0 12px; gap: 8px}
  #tabs button {min-height: 54px; font-size: 15px; gap: 6px; padding: 0}
  #tabs svg {width: 17px}
  #surface, #ended {padding: 40px 13px 30px}
  .art {width: 204px; margin-bottom: 22px}
  #drag {font-size: 14px}
  footer {font-size: 13px; padding: 16px 18px}
  li, .title {padding: 15px 16px}
  .line {flex-wrap: wrap}
  .info {flex-basis: 145px}
}
@media (max-width: 540px) {
  #pair > div {flex-direction: column}
  #connect {width: 192px; min-height: 48px}
}
@media (max-width: 375px) {
  #tabs button {font-size: 14px}
  #tabs svg {display: none}
  header img {height: 16px; margin-block: 5px}
  .product {font-size: 13px}
  #connection {font-size: 9px; letter-spacing: 0; gap: 5px}
}
#library{--pad:32px;--g:1fr 124px 87px 42px}
button,input,select,a{-webkit-tap-highlight-color:transparent}
select{font:inherit;font-size:14px;color:inherit;background:var(--paper);border:1px solid var(--line);border-radius:8px;padding:0 10px;min-height:40px}
a{color:inherit;text-decoration:none}
button.simple,#library button{background:none;color:inherit;border:0;padding:0;min-height:38px;justify-content:flex-start;font-size:inherit}
#library button:hover,a:hover{text-decoration:underline;text-underline-offset:3px}
#library button:disabled{opacity:.3;cursor:default}
.toolbar{padding:19px var(--pad) 0}
.path,.filters,.bar,.pager,.pages,.find,.book,.entry,label,.kind{display:flex;align-items:center;gap:10px}
.path{font-size:clamp(17px,3vw,21px);line-height:1.15;letter-spacing:-.4px;flex-wrap:wrap;gap:2px 8px;margin-bottom:16px}
.path strong{font-weight:500;line-height:38px}
.path span{color:var(--muted)}
#library .path button{color:var(--muted);font-weight:450}
.find{flex:1;min-width:0;padding:0 12px;border:1px solid var(--line);border-radius:8px;color:var(--muted)}
.find:focus-within{outline:2px solid var(--ink)}
#filter{background:var(--paper);width:100%;min-width:0;min-height:44px;font:inherit;letter-spacing:normal;text-align:left;padding:0;border:none;outline:0;color:var(--ink)}
#scope{min-height:46px}
.bar,.pager{justify-content:space-between;font-size:14px;color:var(--muted);font-variant-numeric:tabular-nums}
.bar{margin:12px 0}.bar label{min-height:30px;gap:7px;white-space:nowrap;cursor:pointer}
#art{width:17px;height:17px;min-height:0;accent-color:var(--ink);margin:0}
.cols,.entry{display:grid;grid-template-columns:var(--g);padding:0 var(--pad);column-gap:12px;border-top:1px solid var(--line);align-items:center}
.cols{background:var(--ground);color:var(--muted);font-size:13px}
.entry{min-height:53px;font-size:15px;overflow-wrap:anywhere;padding-block:6px}
.entry:hover{background:var(--ground)}
.entry small{display:block;color:var(--muted);font-size:13px;letter-spacing:0;font-weight:400}
.entry>.date,.entry>.size{color:var(--muted);font-size:13px;font-variant-numeric:tabular-nums}
.entry svg,.path svg{flex:none}
.book{font-weight:500;gap:14px;min-width:0}
.kind{font:500 10px Plex,sans-serif;width:32px;height:36px;border:1px solid var(--line);border-radius:3px;justify-content:center;flex:none}
.folder .kind,.path>span:first-child{width:24px;border:none;display:grid;place-items:center;flex:none}
.folder .book{gap:8px}
.folder{cursor:pointer}
#library .folder button{text-align:left;overflow-wrap:anywhere}
.action{display:grid;place-items:center;min-height:42px}
.action:hover{background:var(--hatch);border-radius:5px}
.pager{position:sticky;bottom:0;background:var(--paper);border-top:1px solid var(--line);padding:11px var(--pad);gap:10px;flex-wrap:wrap}
#library .pages button{font-size:26px;border:1px solid var(--line);min-width:40px;min-height:40px;border-radius:5px;justify-content:center;line-height:1}
.pages{margin-left:auto;gap:5px}
.kind img{height:100%;width:100%;object-fit:contain}
.kind.cover{width:44px;height:64px}
.path>*{overflow-wrap:anywhere;min-width:0}
#library .action{justify-content:center;text-decoration:none}
.empty{padding:48px 25px;text-align:center}
@media(max-width:680px){
#library{--pad:14px;--g:1fr 66px 35px}.date,[data-sort=date]{display:none}
.entry,.cols{column-gap:5px}.entry{font-size:14px}.book{gap:9px}.entry>.size{font-size:12px}
#filter{font-size:16px}.find{padding:0 8px;gap:6px}.filters{gap:6px}select{font-size:13px;padding:0 4px}
#range{font-size:12px}.pager{gap:5px}.bar{font-size:13px}.path{margin-bottom:10px}.toolbar{padding-top:10px}
}
@media(max-width:410px){#range{flex-basis:100%}.pager{padding-block:6px}.entry small{font-size:12px}}
.bulk {display: flex; align-items: center; justify-content: space-between; font-size: 14px; gap: 8px; flex-wrap: wrap}
#library #zip {gap: 6px; font-weight: 500; margin-left: auto}
#zipStatus + .filters {margin-top: 8px}
.toolbar .path {margin-bottom: 2px}
.pick {width: 18px; height: 18px; min-height: 0; accent-color: var(--ink); margin: 0 auto; cursor: pointer}
#zipStatus {font-size: 14px; overflow-wrap: anywhere}
</style>
</head>
<body>
<header>
  <img src="/transfer/kobalt-stacked-horizontal-bare.svg" alt="Kobalt">
  <span class="product">Wi-Fi Transfer</span>
  <span id="connection" role="status">Not connected</span>
</header>
<main>
<section id="ended" hidden aria-labelledby="endTitle">
  <svg aria-hidden="true" viewBox="0 0 100 80" fill="var(--paper)" stroke="currentColor"
       stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round">
    <rect x="17" y="6" width="56" height="68" rx="6"/>
    <path d="M17 67q0-6 6-6h50M26 7v54M24 68h36"/>
    <path class="ribbon" d="M48 6v24l7-6 7 6V6" fill="currentColor"/>
    <circle cx="74" cy="56" r="20"/>
    <path d="M66 56h16"/>
  </svg>
  <h1 id="endTitle">Session has ended</h1>
  <p>You can close this tab.</p>
  <p>To transfer more books, open <strong>Transfer&nbsp;Books</strong> on your e-reader and pair again.</p>
</section>
<div id="session">
<p id="offline" role="alert" hidden>Your e-reader has disconnected.</p>
<nav id="tabs" aria-label="Transfer direction" hidden>
  <button type="button" id="sendTab" aria-controls="surface" aria-pressed="true">
    <svg aria-hidden="true" viewBox="0 0 24 24" width="19" height="19" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"><path d="M12 16V3m-5 5 5-5 5 5M3 15v4q0 2 2 2h14q2 0 2-2v-4"/></svg>
    Send books
  </button>
  <button type="button" id="saveTab" aria-controls="library" aria-pressed="false">
    <svg aria-hidden="true" viewBox="0 0 24 24" width="19" height="19" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"><path d="M12 3v13m-5-5 5 5 5-5M3 15v4q0 2 2 2h14q2 0 2-2v-4"/></svg>
    Download books
  </button>
</nav>
<section id="library" hidden>
<div class="toolbar">
<div class="path" id="path"></div>
<div class="bulk" hidden><button id="selectFolders">Select folders</button><button id="zip"></button></div>
<p id="zipStatus" role="status"></p>
<div class="filters"><label class="find"><svg width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><circle cx="10" cy="10" r="7"/><path d="M15 15L22 22"/></svg><input id="filter" maxlength="256" type="search" placeholder="Search this folder" aria-label="Search by filename, title or author"></label>
<select id="scope" aria-label="Browse"><option value="folder">This folder</option><option value="all">All books</option></select></div>
<div class="bar"><span id="summary"></span><label><input id="art" type="checkbox"> Show covers</label></div></div>
<div class="cols"><button data-sort="name">Name ↑</button><button data-sort="date">Modified</button><button data-sort="size">Size</button><span></span></div>
<div id="items"></div>
<div class="pager"><div id="range" aria-live="polite"></div><select id="limit" aria-label="Entries per page"><option value="25">25 / page</option><option selected value="50">50 / page</option><option value="100">100 / page</option></select>
<div class="pages"><button id="prev" aria-label="Previous page">‹</button><select id="page" aria-label="Go to page"></select><button id="next" aria-label="Next page">›</button></div></div>
</section>
<div id="surface">
<svg class="art" viewBox="0 0 310 162" aria-hidden="true" fill="var(--paper)" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round">
<defs>
 <g id="fir" fill="currentColor" stroke="none"><path d="M0 0l-4 12 2-1-5 11 4-2-6 13 8-3v6h2v-6l8 3-6-13 4 2-5-11 2 1z"/></g>
 <clipPath id="frame"><rect x="180" y="21" width="93" height="111" rx="1"/></clipPath>
</defs>
<ellipse cx="153" cy="151" rx="139" ry="3" stroke="none" fill="currentColor" opacity=".11"/>
<path d="M8 150h294" stroke-width="1.5"/>
<g transform="rotate(5 231 148)">
 <rect x="168" y="12" width="113" height="139" rx="8" fill="currentColor"/>
 <rect x="171" y="11" width="111" height="139" rx="8"/>
 <g clip-path="url(#frame)" stroke-width="1.25">
 <path fill="var(--ground)" d="M180 21h93v112h-93Z"/>
 <circle cx="238" cy="58" r="15" fill="#dc7049" stroke="none"/>
 <path d="M185 54h20m-10-4h16m45-10h20M217 42l4 2 3-3m-14-6 3 2 3-3"/>
 <path d="M164 95l36-30 9 8 7-5 23 22 17-11 28 9v49H164Z"/>
 <path d="M180 81l22-8 9 9 4-2 14 8m-52 2 21-9 10 5 5-1 16 6m-50 2 16-6 16 6" />
 <path d="M212 99q13-9 24-14l16-15 6 4 8-8 15 9v36z" fill="currentColor"/>
 <path d="M177 97h101v40H177Z"/>
 <path d="M185 102h70m-46 5h31m5 0h22m-63 5h25m-3 5h31m-52 6h28m-17 5h19" />
 <path d="M171 92l47 12-47 2zm113 13-38 9 36 2zm-109 13 56 15h-55z" fill="currentColor"/>
 <use href="#fir" x="188" y="69"/><use href="#fir" x="198" y="81"/><use href="#fir" x="186" y="95"/>
 <use href="#fir" x="264" y="72"/><use href="#fir" x="273" y="61"/>
 </g>
 <rect x="180" y="21" width="93" height="111" rx="1" fill="none"/>
 <path d="M222 141h10" stroke-width="2.5"/>
</g>
<path d="M154 126H35q-12 0-12 12t12 12h119v-4h-4v-16h4Z" fill="currentColor"/>
<path d="M151 130H36q-9 0-9 8t9 8h115q-4-7 0-16Z" stroke="none"/>
<path d="M39 135h106m-81 4h52m-77 3h83" stroke-width=".95"/>
<path d="M156 100H45v26h111q10 0 10-13t-10-13Z"/>
<path d="M54 100v26m5-26v26m90-26v26m4-26v26M83 113h39" stroke-width="1.5"/>
<path d="M143 76H31q-11 0-11 12t11 12h112v-4q-5-7 0-16Z"/>
<path d="M144 80H32q-8 0-8 8t8 8h112m-110-9h97m-94 4h87" fill="none" stroke-width="1.25"/>
<path d="M56 87v25l7-6 7 6V87Z" fill="#dc7049" stroke-width="1.6"/>
<g fill="none" stroke-width="2.5">
<path d="M67 58q27-49 90-20" stroke-dasharray="3 7"/>
<path d="m148 26 12 13-17 3"/>
</g>
</svg>
  <h1 id="headline">Connect to Kobalt</h1>
  <noscript>Turn on JavaScript in your browser to transfer books.</noscript>
  <form id="pair" hidden>
    <label for="code">Enter the four-digit PIN shown on your reader.</label>
    <div>
      <span class="pinGroup">
        <input id="code" inputmode="numeric" autocomplete="one-time-code"
               pattern="[0-9]{4}" maxlength="4" required aria-label="PIN">
        <span aria-hidden="true"></span><span aria-hidden="true"></span>
        <span aria-hidden="true"></span><span aria-hidden="true"></span>
      </span>
      <button id="connect" type="submit">Connect</button>
    </div>
    <p id="warning" role="alert"></p>
  </form>
  <section id="transfer" hidden>
    <p id="drag"></p>
    <input id="files" data-limit="@LIMIT@" type="file" multiple hidden data-extensions="@EXTENSIONS@" accept="@EXTENSIONS@,.zip,application/zip,application/epub+zip,application/x-kobo-epub+zip,application/x-fictionbook+xml,text/markdown,text/x-markdown,text/plain">
    <button id="choose" type="button">
      <svg aria-hidden="true" width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round"><path d="M12 5v14M5 12h14"/></svg>
      Send books to Kobalt
    </button>
  </section>
</div>
<section id="queue" hidden>
  <div class="title"><h2>Transfers</h2><span id="total" role="status"></span></div>
  <ol id="list"></ol>
</section>
<footer id="hint" hidden>When you’re finished, tap <strong>End Wi-Fi Transfer</strong> on your e-reader.</footer>
</div>
</main>
<script>
'use strict';
const byId = id => document.getElementById(id);
const form = byId('pair'), code = byId('code'), connect = byId('connect');
const connection = byId('connection'), warning = byId('warning');
const drop = byId('surface'), files = byId('files'), list = byId('list');
const lost = 'Check that your reader is still on the transfer screen and on the same Wi-Fi network.';
let token = '', online = false, missedAt = 0, ended = false, activeUpload;
// Keep a single native input for keyboards, accessibility and one-time codes.
const cells = Array.from(document.querySelectorAll('.pinGroup > span'));
function drawPin() {
  const start = code.selectionStart, end = code.selectionEnd;
  cells.forEach((cell, i) => {
    cell.textContent = code.value[i] || '';
    cell.classList.toggle('current', document.activeElement === code &&
      (start === end ? i === Math.min(start, cells.length - 1) : i >= start && i < end));
  });
}
code.oninput = () => {
  const digits = code.value.replace(/\D/g, '');
  if (digits !== code.value) code.value = digits;
  drawPin();
};
code.onpaste = event => {
  const digits = event.clipboardData.getData('text').replace(/\D/g, '');
  if (digits.length !== cells.length) return;
  event.preventDefault();
  code.value = digits;
  drawPin();
};
code.onpointerdown = event => {
  if (event.button !== 0) return;
  event.preventDefault();
  code.focus();
  const bounds = code.getBoundingClientRect();
  const index = Math.floor((event.clientX - bounds.left) * cells.length / bounds.width);
  const position = Math.max(0, Math.min(index, code.value.length));
  code.setSelectionRange(position, Math.min(position + 1, code.value.length));
  drawPin();
};
for (const type of ['focus', 'blur', 'keyup', 'select']) code.addEventListener(type, drawPin);
document.addEventListener('selectionchange', drawPin);

const extensions = files.dataset.extensions.split(',');
const maxBytes = Number(files.dataset.limit), maxSize = maxBytes / 1e6 + ' MB';
const aliases = {'.kepub.epub': 'KePub', '.epub3': 'EPUB', '.fb2.zip': 'FB2',
                 '.markdown': 'Markdown', '.md': 'Markdown'};
const formats = [...new Set(extensions.map(ext => aliases[ext] || ext.slice(1).toUpperCase()))];
const drag = byId('drag');
drag.textContent = 'DRM-free ' + (Intl.ListFormat ? new Intl.ListFormat('en-GB').format(formats)
                                                 : formats.join(', '));
drag.title = extensions.join(', ');
drag.append(document.createElement('br'), 'Up to ' + maxSize + ' per book');
const compact = matchMedia('(pointer: coarse), (max-width: 680px)');
function uploadHeading() {
  if (token) byId('headline').textContent = compact.matches ? 'Send to your e-reader' : 'Drop books here';
}
compact.addEventListener('change', uploadHeading);

function setConnection(state) {
  if (ended) return;
  const wasOnline = online;
  online = state === 'connected';
  connection.className = state;
  connection.textContent = online ? 'Connected' : state === 'reconnecting' ? 'Reconnecting…' : 'Disconnected';
  byId('offline').hidden = state !== 'disconnected';
  byId('choose').disabled = files.disabled = !online;
  list.querySelectorAll('button').forEach(button => button.disabled = !online);
  if (!online) drop.classList.remove('over');
  else run();
  if (token && wasOnline !== online) render();
}
function missed() {
  if (!missedAt) missedAt = Date.now();
  setConnection(Date.now() - missedAt < 6500 ? 'reconnecting' : 'disconnected');
}
function endSession() {
  ended = true;
  clearTimeout(zipTimer);
  online = false;
  token = '';
  clearTimeout(timer);
  pending.length = covers.length = 0;
  ticket++;
  if (request) request.abort();
  if (observer) observer.disconnect();
  if (activeUpload) activeUpload.abort();
  files.disabled = byId('choose').disabled = true;
  byId('session').hidden = true;
  byId('ended').hidden = false;
  connection.className = 'ended';
  connection.textContent = 'Session Ended';
  scrollTo(0, 0);
}
// One authenticated stream carries both heartbeats and the final notice.
// EOF alone may be a temporary network interruption.
async function heartbeat() {
  const controller = new AbortController();
  let timeout;
  function arm(ms) {
    clearTimeout(timeout);
    timeout = setTimeout(() => controller.abort(), ms);
  }
  arm(3500);
  try {
    const response = await fetch('/status', {method: 'POST', cache: 'no-store',
      headers: {Authorization: 'Bearer ' + token, 'X-Kobalt-Watch': '1'}, signal: controller.signal});
    if (!response.ok) throw Error();
    const reader = response.body.getReader();
    const decoder = new TextDecoder();
    let buffer = '';
    for (;;) {
      const {value, done} = await reader.read();
      if (done) break;
      const lines = (buffer + decoder.decode(value, {stream: true})).split('\n');
      buffer = lines.pop();
      if (buffer.length > 10) throw Error();
      for (const line of lines) {
        if (line === 'ended') return endSession();
        if (line !== 'connected') throw Error();
        arm(7500);
        missedAt = 0;
        if (!online) setConnection('connected');
      }
    }
  } catch {
    // A timeout and a dropped socket use the same reconnect path.
  } finally {
    clearTimeout(timeout);
    controller.abort();
    if (!ended) {
      missed();
      setTimeout(heartbeat, 1500);
    }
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
    uploadHeading();
    history.replaceState(view, '');
    code.value = '';
    setConnection('connected');
    byId('tabs').hidden = false;
    heartbeat();
    byId('transfer').hidden = false;
  } catch {
    warning.textContent = lost;
  } finally {
    connect.disabled = false;
    form.hidden = !!token;
    if (!token) connection.textContent = 'Not connected';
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
  if (!file.size || file.size > maxBytes) return fail('Choose a book between 1 byte and ' + maxSize + '.');
  const lower = file.name.toLowerCase();
  if (lower.startsWith('.') || lower.endsWith('.txt.epub') ||
      !extensions.some(suffix => lower.endsWith(suffix)))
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
    activeUpload = xhr;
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
      if (!view.send) render(scrollY);
      bytes += file.size;
      updateTotal();
    };
    xhr.onerror = () => { missed(); fail(lost, true); };
    xhr.onloadend = () => {
      activeUpload = null;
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
const fmt = (n) => n.toLocaleString('en-US');
const icon = (d, fill = 'none') =>
  '<svg width="23" height="23" viewBox="0 0 24 24" fill="' +
  fill +
  '" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="' +
  d +
  '"/></svg>';
const folder = icon(
  'M2 7V5a1 1 0 0 1 1-1h6l2 2h10a1 1 0 0 1 1 1v11a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2ZM2 9h20',
  'var(--hatch)'
);
const down = icon('M12 3v12m-5-5 5 5 5-5M4 16v4h16v-4');
let ticket = 0,
  timer,
  observer,
  loading = 0,
  request;
const covers = [];
let view = {
  path: '',
  scope: 'folder',
  sort: 'name',
  desc: 0,
  page: 1,
  limit: 50,
  q: '',
  art: false,
  send: true
};
history.scrollRestoration = 'manual';
function go(p, replace = false, keep = false) {
  clearTimeout(timer);
  history.replaceState({ ...view, y: scrollY }, '');
  view = { ...view, page: 1, y: keep ? scrollY : 0, ...p };
  history[replace ? 'replaceState' : 'pushState'](view, '');
  render();
}
window.onpopstate = (e) => {
  clearTimeout(timer);
  if (token && e.state) {
    view = e.state;
    render();
  }
};
function openDir(path) {
  go({ path, scope: 'folder', q: '', send: false });
}
byId('sendTab').onclick = () => go({ send: true, page: view.page });
byId('saveTab').onclick = () => go({ send: false, page: view.page });
byId('filter').oninput = (e) => {
  clearTimeout(timer);
  timer = setTimeout(() => go({ q: e.target.value }, true), 180);
};
byId('scope').onchange = (e) => go({ scope: e.target.value });
byId('art').onchange = (e) => go({ art: e.target.checked, page: view.page }, true, true);
byId('prev').onclick = () => go({ page: view.page - 1 });
byId('next').onclick = () => go({ page: view.page + 1 });
byId('page').onchange = (e) => go({ page: +e.target.value });
byId('limit').onchange = (e) => go({ limit: +e.target.value });
document
  .querySelectorAll('[data-sort]')
  .forEach(
    (b) =>
      (b.onclick = () =>
        go({
          sort: b.dataset.sort,
          desc: b.dataset.sort === view.sort ? 1 - view.desc : +(b.dataset.sort !== 'name')
        }))
  );
function getBook(route, name, signal) {
  const headers = { Authorization: 'Bearer ' + token };
  if (name) headers['X-Kobalt-Name'] = encodeURIComponent(name);
  return fetch('/' + route, { method: 'POST', headers, signal, cache: 'no-store' });
}
function loadCovers() {
  while (online && loading < 2 && covers.length) {
    const icon = covers.shift();
    if (!icon.isConnected || !view.art) continue;
    loading++;
    getBook('thumbnail', icon.dataset.name)
      .then(async (response) => {
        if (!response.ok || !icon.isConnected) return;
        const image = new Image();
        image.alt = '';
        image.onload = image.onerror = (event) => {
          URL.revokeObjectURL(image.src);
          if (event.type === 'load' && icon.isConnected) {
            icon.textContent = '';
            icon.appendChild(image);
          }
        };
        image.src = URL.createObjectURL(await response.blob());
      })
      .catch(() => {})
      .finally(() => {
        loading--;
        loadCovers();
      });
  }
}
function add(el, tag, text, cls = '') {
  let x = document.createElement(tag);
  x.textContent = text;
  x.className = cls;
  el.append(x);
  return x;
}
const bookCount = count => fmt(count) + (count === 1 ? ' book' : ' books');
const selected = new Map(), zipButton = byId('zip'), selectButton = byId('selectFolders');
const zipStatus = byId('zipStatus');
let selecting = false, base = null, downloading = false, zipTimer;
function updateBulk() {
  selectButton.textContent = selecting ? 'Cancel' : 'Select folders';
  zipButton.disabled = !online || downloading || (selecting && !selected.size);
  zipButton.innerHTML = down;
  const count = [...selected.values()].reduce((a, b) => a + b, 0);
  zipButton.append(selecting ? 'Download ZIP (' + bookCount(count) + ')'
                             : 'Download folder (.zip)');
}
selectButton.onclick = () => {
  selecting = !selecting;
  selected.clear();
  render(scrollY);
};
function finishZip(message) {
  downloading = false;
  zipStatus.textContent = message;
  updateBulk();
}
async function checkZip(key) {
  if (ended) return;
  if (online) {
    try {
      const response = await getBook('archive-status', key);
      const result = await response.text();
      if (result !== 'pending') return finishZip(result === 'sent' ? '' : result);
    } catch {
      // The heartbeat handles temporary interruptions.
    }
  }
  if (!ended) zipTimer = setTimeout(() => checkZip(key), 1500);
}
zipButton.onclick = async () => {
  if (!online || downloading) return;
  downloading = true;
  updateBulk();
  zipStatus.textContent = 'Preparing ZIP…';
  try {
    const response = await fetch('/archive', {
      method: 'POST', headers: {Authorization: 'Bearer ' + token},
      body: JSON.stringify(selecting ? [...selected.keys()] : [view.path])
    });
    const key = await response.text();
    if (ended) return;
    if (!response.ok) return finishZip(key);
    if (!/^[0-9a-f]{32}$/.test(key)) throw Error();
    // Hand the stream to the browser's download manager. Never build a Blob.
    const link = document.createElement('a');
    link.href = '/folder.zip?' + key;
    link.download = '';
    document.body.append(link);
    link.click();
    link.remove();
    zipStatus.textContent = 'Downloading ZIP…';
    zipTimer = setTimeout(() => checkZip(key), 1500);
  } catch {
    finishZip('Could not start the ZIP download. Try again.');
  }
};
function row(b, root) {
  const line = add(byId('items'), 'div', '', 'entry' + (b.folder ? ' folder' : ''));
  const title = add(line, b.folder ? 'button' : 'div', '', 'book');
  if (b.folder) {
    add(title, 'span', '', 'kind').innerHTML = folder;
    line.onclick = () => openDir(b.path);
  } else {
    const kind = add(title, 'span', b.format, 'kind');
    if (observer && b.thumbnail) {
      kind.classList.add('cover');
      kind.dataset.name = b.path;
      observer.observe(kind);
    }
  }
  const info = add(title, 'span', b.name);
  if (!b.folder) {
    const parts = [b.author];
    if (view.scope === 'all') parts.push([root, ...b.path.split('/').slice(0, -1)].join('/'));
    add(info, 'small', parts.filter(Boolean).join(' · '));
  }
  add(line, 'span', new Date(b.modified).toLocaleDateString(), 'date');
  add(line, 'span', b.folder ? bookCount(b.count) : size(b.size), 'size');
  const button = add(line, b.folder ? 'span' : 'button', '', 'action');
  if (b.folder) {
    if (selecting) {
      const check = add(button, 'input', '', 'pick');
      check.type = 'checkbox';
      check.checked = selected.has(b.path);
      check.setAttribute('aria-label', 'Select ' + b.name);
      check.onchange = () => {
        if (check.checked) selected.set(b.path, b.count);
        else selected.delete(b.path);
        updateBulk();
      };
      button.onclick = event => {
        event.stopPropagation();
        if (event.target !== check) check.click();
      };
      line.onclick = () => check.click();
    } else button.innerHTML = icon('M9 6l6 6-6 6');
    return;
  }
  button.innerHTML = down;
  button.title = 'Download ' + b.name;
  button.setAttribute('aria-label', button.title);
  const result = add(info, 'small', '');
  result.setAttribute('role', 'status');
  button.onclick = async () => {
    if (!online) return;
    button.disabled = true;
    result.textContent = 'Downloading…';
    try {
      const response = await getBook('download', b.path);
      if (!response.ok) throw Error();
      const blob = await response.blob();
      if (!online || blob.size !== b.size) throw Error();
      const link = document.createElement('a');
      link.download = b.name;
      link.href = URL.createObjectURL(blob);
      document.body.appendChild(link);
      link.click();
      link.remove();
      setTimeout(() => URL.revokeObjectURL(link.href), 60000);
      result.textContent = 'Copy sent to your browser.';
    } catch {
      result.textContent = 'Download failed. Try again.';
    } finally {
      button.disabled = !online;
    }
  };
}
async function render(y = view.y) {
  if (ended) return;
  if (request) request.abort();
  if (observer) observer.disconnect();
  observer = null;
  covers.length = 0;
  const n = ++ticket;
  zipButton.parentElement.hidden = true;
  byId('sendTab').setAttribute('aria-pressed', view.send);
  byId('saveTab').setAttribute('aria-pressed', !view.send);
  byId('library').hidden = view.send;
  drop.hidden = byId('hint').hidden = !view.send;
  byId('queue').hidden = !view.send || !list.childElementCount;
  if (view.send) {
    scrollTo(0, y || 0);
    return;
  }
  byId('scope').value = view.scope;
  byId('filter').value = view.q;
  byId('filter').placeholder = view.scope === 'all' ? 'Search all books' : 'Search this folder';
  byId('art').checked = view.art;
  byId('limit').value = view.limit;
  try {
    byId('summary').textContent = 'Looking for books…';
    byId('items').replaceChildren();
    if (!online) {
      byId('summary').textContent = lost;
      return;
    }
    request = new AbortController();
    const r = await getBook('books', JSON.stringify(view), request.signal);
    if (!r.ok) throw Error();
    const data = await r.json();
    if (n !== ticket) return;
    if (view.art && 'IntersectionObserver' in window) {
      observer = new IntersectionObserver(
        (entries) => {
          if (n !== ticket) return;
          for (const entry of entries)
            if (entry.isIntersecting) {
              observer.unobserve(entry.target);
              covers.push(entry.target);
            }
          loadCovers();
        },
        { rootMargin: '220px' }
      );
    }
    if (view.scope !== 'all') view.path = data.path;
    if (base !== data.path || view.scope === 'all') {
      base = data.path;
      selected.clear();
      selecting = false;
    }
    zipButton.parentElement.hidden = view.scope === 'all';
    selectButton.hidden = !selecting && !data.hasFolders;
    updateBulk();
    view.page = data.page;
    history.replaceState(view, '');
    byId('path').replaceChildren();
    add(byId('path'), 'span', '').innerHTML = folder;
    const pieces = [data.root, ...data.path.split('/').filter(Boolean)];
    if (view.scope === 'all') pieces.push('All books');
    pieces.forEach((v, i) => {
      if (i) add(byId('path'), 'span', '›');
      if (i === pieces.length - 1) add(byId('path'), 'strong', v);
      else add(byId('path'), 'button', v).onclick = () => openDir(pieces.slice(1, i + 1).join('/'));
    });
    byId('summary').textContent = view.q
      ? fmt(data.total) + (data.total === 1 ? ' match' : ' matches')
      : bookCount(data.books) + ' in ' + data.root;
    document.querySelectorAll('[data-sort]').forEach((b) => {
      let k = b.dataset.sort;
      b.textContent =
        { name: 'Name', date: 'Modified', size: 'Size' }[k] +
        (view.sort === k ? (view.desc ? ' ↓' : ' ↑') : '');
    });
    byId('items').replaceChildren();
    data.items.forEach((b) => row(b, data.root));
    if (!data.total)
      add(
        byId('items'),
        'p',
        view.q ? 'No matches. Try another title or author.' : 'No books in this folder yet.',
        'empty'
      );
    const start = (view.page - 1) * view.limit;
    byId('range').textContent = data.total
      ? fmt(start + 1) + '–' + fmt(start + data.items.length) + ' of ' + fmt(data.total)
      : '0 results';
    byId('prev').disabled = view.page <= 1;
    byId('next').disabled = view.page >= data.pages;
    byId('page').replaceChildren();
    for (let i = 1; i <= data.pages; i++) byId('page').add(new Option(i + ' / ' + data.pages, i));
    byId('page').value = view.page;
    scrollTo(0, y || 0);
  } catch (e) {
    if (n !== ticket) return;
    byId('summary').textContent = 'Could not load folder. Select Download books to try again.';
  }
}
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
