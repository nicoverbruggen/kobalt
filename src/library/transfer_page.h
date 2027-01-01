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
#connection.ended::before {background: var(--line); border-color: var(--muted)}
#ended {text-align: center; padding: clamp(36px, 8vw, 72px) 20px}
#ended svg {display: block; margin: 0 auto 24px; width: 100px; height: auto}
#ended p {max-width: 39ch; margin: 8px auto 0; text-wrap: balance}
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
  #tabs {gap: 4px; padding-inline: 8px}
}
@media (pointer: coarse) {
  #drag {display: none}
  #choose {margin-bottom: 0}
}
body{padding:24px 12px 60px}main{max-width:860px}
#library{--pad:26px;--g:1fr 124px 87px 42px}
button,input,select,a{-webkit-tap-highlight-color:transparent}
select{font:inherit;font-size:14px;color:inherit;background:var(--paper);border:1px solid var(--line);border-radius:5px;padding:0 10px;min-height:40px}
a{color:inherit;text-decoration:none}
button.simple,#library button{background:none;color:inherit;border:0;padding:0;min-height:38px;justify-content:flex-start;font-size:inherit}
#library button:hover,a:hover{text-decoration:underline;text-underline-offset:3px}
#library button:disabled{opacity:.3;cursor:default}
.toolbar{padding:19px var(--pad) 0}
.path,.filters,.bar,.pager,.pages,.find,.book,.entry,label,.kind{display:flex;align-items:center;gap:10px}
.path{font-size:clamp(17px,3vw,21px);line-height:1.15;letter-spacing:-.4px;flex-wrap:wrap;gap:2px 9px;margin-bottom:16px}
.path strong{font-weight:680;line-height:38px}
.path span{color:var(--muted)}
#library .path button{color:var(--muted);font-weight:450}
.find{flex:1;min-width:0;padding:0 12px;border:1px solid var(--line);border-radius:5px;color:var(--muted)}
.find:focus-within{outline:2px solid var(--ink)}
#filter{width:100%;min-width:0;min-height:44px;font:inherit;letter-spacing:normal;text-align:left;padding:0;border:none;outline:0;color:var(--ink)}
#scope{min-height:46px}
.bar,.pager{justify-content:space-between;font-size:14px;color:var(--muted);font-variant-numeric:tabular-nums}
.bar{margin:12px 0}.bar label{min-height:30px}
#art{width:17px;height:17px;min-height:0;accent-color:var(--ink);margin:0}
.cols,.entry{display:grid;grid-template-columns:var(--g);padding:0 var(--pad);column-gap:12px;border-top:1px solid var(--line);align-items:center}
.cols{background:var(--ground);color:var(--muted);font-size:13px}
.entry{min-height:53px;font-size:15px;overflow-wrap:anywhere;padding-block:6px}
.entry:hover{background:var(--ground)}
.entry small{display:block;color:var(--muted);font-size:13px;letter-spacing:0;font-weight:400}
.entry>.date,.entry>.size{color:var(--muted);font-size:13px;font-variant-numeric:tabular-nums}
.entry svg,.path svg{flex:none}
.book{gap:14px;min-width:0}
.kind{font:bold 10px system-ui;width:32px;height:36px;border:1px solid var(--line);border-radius:3px;justify-content:center;flex:none}
.folder .kind{border:none}
.folder{cursor:pointer}
#library .folder button{text-align:left;overflow-wrap:anywhere}
.action{display:grid;place-items:center;min-height:42px}
.action:hover{background:var(--hatch);border-radius:5px}
.pager{position:sticky;bottom:0;background:var(--paper);border-top:1px solid var(--ink);padding:11px var(--pad);gap:10px;flex-wrap:wrap}
#library .pages button{font-size:26px;border:1px solid var(--line);min-width:40px;min-height:40px;border-radius:5px;justify-content:center;line-height:1}
.pages{margin-left:auto;gap:5px}
.kind img{height:100%;width:100%;object-fit:contain}
.kind.cover{width:44px;height:64px}
.path>*{overflow-wrap:anywhere;min-width:0}
#library .action{justify-content:center}
.empty{padding:48px 25px;text-align:center}
@media(max-width:680px){
body{padding:8px 6px 40px}#library{--pad:14px;--g:1fr 66px 35px}.date,[data-sort=date]{display:none}
.entry,.cols{column-gap:5px}.entry{font-size:14px}.book{gap:9px}.entry>.size{font-size:12px}
#filter{font-size:16px}.find{padding:0 8px;gap:6px}.filters{gap:6px}select{font-size:13px;padding:0 4px}
#range{font-size:12px}.pager{gap:5px}.bar{font-size:13px}.path{margin-bottom:10px}.toolbar{padding-top:10px}
}
@media(max-width:410px){#range{flex-basis:100%}.pager{padding-block:6px}.entry small{font-size:12px}}
</style>
</head>
<body>
<main>
<header>
  <!-- Outlined Instrument Serif wordmark from assets/logos/kobalt-wordmark.svg. -->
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
<section id="ended" hidden aria-labelledby="endTitle">
  <svg aria-hidden="true" viewBox="0 0 100 80" fill="var(--paper)" stroke="currentColor"
       stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round">
    <rect x="17" y="6" width="56" height="68" rx="6"/>
    <path d="M17 67q0-6 6-6h50M26 7v54M24 68h36"/>
    <path d="M48 6v24l7-6 7 6V6" fill="currentColor"/>
    <circle cx="74" cy="56" r="20"/>
    <path d="M66 56h16"/>
  </svg>
  <h1 id="endTitle">Wi-Fi Transfer has ended</h1>
  <p>You can close this tab.</p>
  <p>To transfer more books, open <strong>Transfer Books</strong> on your e-reader and pair again.</p>
</section>
<div id="session">
<p id="offline" role="alert" hidden>Your e-reader has disconnected.</p>
<nav id="tabs" aria-label="Transfer direction" hidden>
  <button type="button" id="sendTab" aria-controls="surface" aria-pressed="true">Send books</button>
  <button type="button" id="saveTab" aria-controls="library" aria-pressed="false">Download</button>
</nav>
<section id="library" hidden>
<div class="toolbar">
<div class="path" id="path"></div>
<div class="filters"><label class="find"><svg width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><circle cx="10" cy="10" r="7"/><path d="M15 15L22 22"/></svg><input id="filter" maxlength="256" type="search" placeholder="Search this folder" aria-label="Search by filename, title or author"></label>
<select id="scope" aria-label="Browse"><option value="folder">This folder</option><option value="all">All books</option></select></div>
<div class="bar"><span id="summary"></span><label><input id="art" type="checkbox"> Covers</label></div></div>
<div class="cols"><button data-sort="name">Name ↑</button><button data-sort="date">Modified</button><button data-sort="size">Size</button><span></span></div>
<div id="items"></div>
<div class="pager"><div id="range" aria-live="polite"></div><select id="limit" aria-label="Entries per page"><option value="25">25 / page</option><option selected value="50">50 / page</option><option value="100">100 / page</option></select>
<div class="pages"><button id="prev" aria-label="Previous page">‹</button><select id="page" aria-label="Go to page"></select><button id="next" aria-label="Next page">›</button></div></div>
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
      Send books to Kobalt
    </button>
    <p id="drag">or drop books here</p>
  </section>
</div>
<section id="queue" hidden>
  <div class="title"><h2>Transfers</h2><span id="total" role="status"></span></div>
  <ol id="list"></ol>
</section>
<footer id="hint" hidden>Keep this page open while sending books.<br>Then tap <strong>End Wi-Fi Transfer</strong> on your reader.</footer>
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
  add(line, 'span', b.folder ? fmt(b.count) + ' books' : size(b.size), 'size');
  const button = add(line, b.folder ? 'span' : 'button', '', 'action');
  if (b.folder) {
    button.innerHTML = icon('M9 6l6 6-6 6');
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
      ? fmt(data.total) + ' matches'
      : fmt(data.books) + ' books in ' + data.root;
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
    byId('summary').textContent = 'Could not load folder. Select Download to try again.';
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
