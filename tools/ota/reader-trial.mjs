// Local PocketBook and Kindle trials. Only the newer ZIP is downloadable.
import { execFileSync } from 'node:child_process';
import { createHash, X509Certificate } from 'node:crypto';
import { lstatSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { createServer as createStatusServer } from 'node:http';
import { createServer } from 'node:https';
import { isIPv4 } from 'node:net';
import { join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';

const port = 8792;
const digest = data => createHash('sha256').update(data).digest('hex');

export function feedUrl(ip) {
    if (!isIPv4(ip) || !/^(10|127|192\.168|172\.(1[6-9]|2\d|3[01]))\./.test(ip))
        throw new Error('Choose a private IPv4 address or loopback');
    return 'https://' + ip + ':' + port + '/release.json';
}

export function init(ip, dir) {
    const url = feedUrl(ip);
    mkdirSync(dir, { mode: 0o700 });
    const openssl = args => execFileSync('openssl', args, { cwd: dir, stdio: 'pipe' });
    const request = ['req', '-newkey', 'rsa:2048', '-nodes'];
    try {
        openssl([...request, '-x509', '-days', '15', '-subj', '/CN=Kobalt disposable reader trial',
                 '-addext', 'basicConstraints=critical,CA:TRUE,pathlen:0',
                 '-addext', 'keyUsage=critical,keyCertSign,cRLSign', '-keyout', 'ca.key', '-out', 'ca.pem']);
        openssl([...request, '-new', '-subj', '/CN=' + ip, '-keyout', 'server.key', '-out', 'server.csr']);
        const addresses = [...new Set([ip, '127.0.0.1'])].map(address => 'IP:' + address);
        writeFileSync(join(dir, 'server.ext'), [
            'basicConstraints=critical,CA:FALSE', 'keyUsage=critical,digitalSignature,keyEncipherment',
            'extendedKeyUsage=serverAuth', 'subjectAltName=' + addresses.join(','), ''
        ].join('\n'));
        openssl(['x509', '-req', '-in', 'server.csr', '-CA', 'ca.pem', '-CAkey', 'ca.key',
                 '-set_serial', '1', '-days', '14', '-extfile', 'server.ext', '-out', 'server.pem']);
    } finally {
        for (const file of ['ca.key', 'server.csr', 'server.ext'])
            rmSync(join(dir, file), { force: true });
    }
    console.log(url, join(dir, 'ca.pem'));
}

function credentials(ip, dir) {
    const cert = readFileSync(join(dir, 'server.pem'));
    const ca = readFileSync(join(dir, 'ca.pem'));
    const leaf = new X509Certificate(cert);
    if (!leaf.checkIP(ip) || !leaf.verify(new X509Certificate(ca).publicKey)
        || Date.now() < Date.parse(leaf.validFrom) || Date.now() >= Date.parse(leaf.validTo))
        throw new Error('Wrong or expired trial certificate. Start a new trial.');
    return { cert, ca, key: readFileSync(join(dir, 'server.key')) };
}

// Inspect our own local build artifacts. Use the same snapshot for validation and serving.
function inspect(file, dir, url, ca) {
    const stat = lstatSync(file);
    if (!stat.isFile() || !stat.size || stat.size > 256 * 1024 * 1024)
        throw new Error('Expected a local reader ZIP up to 256 MiB');
    const zip = readFileSync(file);
    const cwd = mkdtempSync(join(dir, 'inspect-'));
    try {
        writeFileSync(join(cwd, 'package.zip'), zip);
        const tar = (...args) => execFileSync('cmake', ['-E', 'tar', ...args], { cwd, encoding: 'utf8' });
        const names = tar('tf', 'package.zip').trimEnd().split('\n');
        const entries = new Set(names);
        if (names.length > 4096 || entries.size !== names.length)
            throw new Error('Too many or duplicate package entries');
        const kindle = entries.has('kobalt/assets/manifest.json');
        const target = kindle ? 'kindle' : 'pocketbook';
        const root = kindle ? 'kobalt/' : 'applications/kobalt/';
        const manifest = root + 'assets/manifest.json';
        const binaries = new Map();
        const required = kindle ? ['Kobalt-build.json', 'kobalt/launcher/launch.sh', 'kobalt/launcher/runtime.sh',
            'kobalt/launcher/supervisor.sh', 'documents/Kobalt.sh', 'extensions/kobalt/config.xml',
            'extensions/kobalt/menu.json'] : ['applications/kobalt.app', 'system/bin/kobalt.app'];
        for (const abi of kindle ? ['kindle-armhf', 'kindle-softfp'] : ['', '-armhf']) {
            const path = name => root + (kindle ? 'runtime/' + abi + '/' + name : name.replace('/', abi + '/'));
            binaries.set(abi, path('bin/kobalt'));
            required.push(path('bin/qt.conf'), path('lib/libQt6Core.so.6'),
                          path('plugins/platforms/libq' + target + '.so'),
                          path('plugins/sqldrivers/libqsqlite.so'), path('plugins/tls/libqopensslbackend.so'));
            if (kindle)
                required.push(path('bin/kobalt-device-info'), path('bin/kobalt-power-bridge'), path('bin/kobalt-repaint'));
        }
        const files = [manifest, ...binaries.values(), ...required];
        for (const name of files)
            if (!entries.has(name)) throw new Error('Missing ' + name);
        tar('xf', 'package.zip', ...files);
        for (const name of files) {
            const entry = lstatSync(join(cwd, name));
            if (!entry.isFile() || !entry.size) throw new Error('Invalid ' + name);
        }
        const read = name => readFileSync(join(cwd, name));
        const metadata = read(manifest);
        const { version, readerOta: format, readerTrial, pocketbookRestart, buildNumber } = JSON.parse(metadata);
        if (readerTrial !== true) throw new Error('Expected a local trial package');
        if (!kindle && pocketbookRestart !== 1) throw new Error('PocketBook package does not support restart');
        if (metadata.length > 65536 || format !== target + '-v1'
            || !Number.isInteger(buildNumber) || buildNumber < 1 || buildNumber > 2100000000
            || typeof version !== 'string' || !/^v\d+\.\d+(?:\.\d+)?(?:-(?:alpha|beta|RC|nightly)\.\d+)?$/.test(version))
            throw new Error('Expected a numbered OTA package with a supported version');
        const build = kindle && JSON.parse(read('Kobalt-build.json'));
        if (kindle && (build.target !== target || build.version !== version
                       || build.buildNumber !== buildNumber || build.readerTrial !== true))
            throw new Error('Kindle build identity mismatch');
        for (const [abi, name] of binaries) {
            const binary = read(name);
            if (kindle && digest(binary) !== build.executable_sha256?.[abi])
                throw new Error('Kindle executable checksum mismatch');
            if (!['utf8', 'utf16le'].some(encoding => binary.includes(Buffer.from(url + '\0', encoding)))
                || !binary.includes(ca.toString().trim()))
                throw new Error(name + ' was not built with this trial URL and CA');
        }
        return { target, version, buildNumber, format, zip };
    } finally {
        rmSync(cwd, { recursive: true, force: true });
    }
}

export function trialServer(ip, dir, files, fault = 'none') {
    const url = feedUrl(ip);
    if (![2, 4].includes(files.length)) throw new Error('Supply one or two pairs of starting and update ZIPs');
    if (!['none', 'empty', 'corrupt', 'truncate'].includes(fault)) throw new Error('Unknown trial fault');
    const tls = credentials(ip, dir);
    const feed = { packages: {} };
    const downloads = new Map();
    const offers = [];
    let checks = 0;
    for (let i = 0; i < files.length; i += 2) {
        const base = inspect(files[i], dir, url, tls.ca);
        const { target, version, buildNumber, format, zip } = inspect(files[i + 1], dir, url, tls.ca);
        if (target !== base.target || buildNumber <= base.buildNumber || feed[target + 'Nightly'])
            throw new Error('Each reader needs its own pair with an increasing build number');
        const sha256 = digest(zip);
        const file = 'kobalt-' + target + '-universal-nightly-' + sha256 + '.zip';
        feed[target + 'Nightly'] = { file, version, size: zip.length, sha256, ota: { format, buildNumber } };
        if (fault === 'corrupt') zip[0] ^= 1;
        const offer = { name: target === 'kindle' ? 'Kindle' : 'PocketBook', from: base.version, version, downloads: 0 };
        offers.push(offer);
        if (fault !== 'empty')
            downloads.set('/packages/' + file, { offer, bytes: fault === 'truncate' ? zip.subarray(0, zip.length >> 1) : zip });
        console.log(target, base.version, base.buildNumber, '->', version, buildNumber, sha256);
    }
    const json = Buffer.from(JSON.stringify(fault === 'empty' ? { packages: {} } : feed));
    const server = createServer({ cert: tls.cert, key: tls.key, minVersion: 'TLSv1.2' }, (request, response) => {
        response.setHeader('Cache-Control', 'no-store');
        const manifest = request.url === '/release.json';
        const download = downloads.get(request.url);
        const body = manifest ? json : download?.bytes;
        if (request.method !== 'GET' || !body) return response.writeHead(404).end();
        if (manifest) checks++;
        else download.offer.downloads++;
        response.writeHead(200, { 'Content-Type': manifest ? 'application/json' : 'application/zip',
                                  'Content-Length': body.length });
        response.end(body);
    });
    // Keep diagnostics off the reader-facing listener. Never retain client identifiers.
    const status = createStatusServer((request, response) => {
        if (request.method !== 'GET' || request.url !== '/' || request.headers.host !== '127.0.0.1:' + status.address().port)
            return response.writeHead(404).end();
        const address = server.address();
        if (!address) return response.writeHead(503).end();
        const rows = offers.map(({ name, from, version, downloads }) =>
            '<li><strong>' + name + '</strong> ' + from + ' → ' + version + ' · ZIP requests: ' + downloads + '</li>');
        response.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8', 'Cache-Control': 'no-store',
                                  'Content-Security-Policy': "default-src 'none'; style-src 'unsafe-inline'; frame-ancestors 'none'" });
        response.end(`<!doctype html><html lang="en"><meta charset="utf-8"><meta http-equiv="refresh" content="5">
<meta name="viewport" content="width=device-width, initial-scale=1"><title>Kobalt reader trial</title>
<style>
body { color-scheme: light dark; background: Canvas; color: CanvasText; font: 1rem/1.6 system-ui;
       max-width: 46rem; margin: 8vh auto; padding: 0 1rem; overflow-wrap: anywhere }
ul { padding: 0; list-style: none }
li { border-top: 1px solid GrayText; padding: 1rem 0 }
strong { display: block }
</style>
<main><h1>Kobalt reader trial</h1>
<p>Nightly · Feed checks: ${checks} · Simulated failure: ${fault}</p>
<p><code>https://${address.address}:${address.port}/release.json</code></p>
<ul>${rows.join('')}</ul>
<p>Check About on the reader to confirm installation. This page refreshes every five seconds.</p>
<p>Press Ctrl-C in the terminal to stop the server.</p></main></html>`);
    });
    return { server, status };
}

function pair(ip, dir, target, base, update) {
    if (!['pocketbook', 'kindle'].includes(target) || !base || !update)
        throw new Error('Expected pocketbook or kindle and two prepared native checkouts');
    const trees = [base, update].map(cwd => {
        const git = (...args) => execFileSync('git', args, { cwd, encoding: 'utf8' }).trim();
        if (git('rev-parse', '--is-shallow-repository') !== 'false' || git('status', '--porcelain'))
            throw new Error('Use two clean, full checkouts');
        return { cwd, number: Number(git('rev-list', '--first-parent', '--count', 'HEAD')) };
    });
    if (trees[0].number >= trees[1].number) throw new Error('Update needs a higher first-parent count');
    init(ip, dir);
    return trees.map(({ cwd, number }) => {
        const env = { ...process.env, KOBALT_BUILD_BACKEND: 'native',
                      KOBALT_READER_UPDATE_URL: feedUrl(ip), KOBALT_READER_TRIAL_CA: join(dir, 'ca.pem') };
        execFileSync('bash', ['cmake/' + target + '/build.sh'], { cwd, env, stdio: 'inherit' });
        const file = join(cwd, 'build/kobuild', target, 'Kobalt-' + target + '-universal.zip');
        const result = inspect(file, dir, feedUrl(ip), readFileSync(join(dir, 'ca.pem')));
        if (result.target !== target || result.buildNumber !== number)
            throw new Error('Package does not match the checkout build number');
        console.log('Built', file);
        return file;
    });
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
    try {
        if (process.argv.length === 3 && process.argv[2] === '--help') {
            process.stdout.write(readFileSync(new URL('reader-trial.txt', import.meta.url)));
            process.exitCode = 0;
        } else main();
    } catch (error) {
        console.error(error.message);
        process.exitCode = 1;
    }
}

function main() {
    const { positionals: [action, ip, path, ...args], values } = parseArgs({
        allowPositionals: true, options: { loopback: { type: 'boolean' }, fault: { type: 'string' } }
    });
    if (!path || !['init', 'pair', 'serve', 'verify'].includes(action)
        || (action === 'init' && args.length) || (action === 'pair' && args.length !== 3))
        throw new Error('Usage: node tools/ota/reader-trial.mjs init|pair|serve|verify PRIVATE_IP DIR [see --help]');
    const dir = resolve(path);
    if (action === 'init') init(ip, dir);
    else {
        const files = action === 'pair' ? pair(ip, dir, ...args) : args;
        const { server, status } = trialServer(ip, dir, files, values.fault);
        if (action !== 'verify') {
            const host = values.loopback ? '127.0.0.1' : ip;
            const stop = error => {
                if (error) { console.error(error.message); process.exitCode = 1; }
                server.close();
                status.close();
            };
            server.on('error', stop);
            status.on('error', stop);
            status.listen(port + 1, '127.0.0.1', () => {
                server.listen(port, host, () => {
                    console.log('Serving', feedUrl(host), 'Nightly, fault:', values.fault ?? 'none');
                    console.log('Status http://127.0.0.1:' + (port + 1) + '/ · Press Ctrl-C to stop.');
                });
            });
        }
    }
}
