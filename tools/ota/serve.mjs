// Serve one locally built Kobo ZIP. Read it once so a rebuild cannot change a live offer.
import { execFileSync } from 'node:child_process';
import { createHash, randomBytes } from 'node:crypto';
import { mkdirSync, mkdtempSync, readFileSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { createServer } from 'node:http';
import { isIPv4 } from 'node:net';
import { join } from 'node:path';
import { pathToFileURL } from 'node:url';

const current = '.adds/kobalt/releases/current/';
const library = 'package/libraries/kobalt.so';
const hash = data => createHash('sha256').update(data).digest('hex');

function inspect(zip, url) {
    mkdirSync('build', { recursive: true });
    const cwd = mkdtempSync('build/ota-trial-');
    try {
        writeFileSync(join(cwd, 'package.zip'), zip);
        execFileSync('cmake', ['-E', 'tar', 'xf', 'package.zip', current + 'manifest.json',
                              current + 'version', current + library], { cwd });
        const read = name => readFileSync(join(cwd, current, name));
        const { product, format, target, tag, buildNumber, files } = JSON.parse(read('manifest.json'));
        if (product !== 'kobalt-kobo' || format !== 1 || !['qt5', 'qt6'].includes(target)
            || !Number.isInteger(buildNumber) || buildNumber < 1 || buildNumber > 2100000000
            || !tag || tag !== read('version').toString().trimEnd())
            throw new Error('Expected a numbered Kobo package with a matching version');
        const reader = read(library);
        const entry = files?.['libraries/kobalt.so'];
        if (entry?.size !== reader.length || entry.sha256 !== hash(reader))
            throw new Error('Reader does not match the manifest');
        if (!['ascii', 'utf16le'].some(encoding => reader.includes(Buffer.from(url + '\0', encoding))))
            throw new Error('Reader was built for a different OTA URL');
        return { target, tag, buildNumber };
    } finally {
        rmSync(cwd, { recursive: true, force: true });
    }
}

export function trialServer(url, file) {
    const match = /^http:\/\/([\d.]+):([1-9]\d{0,4})(\/ota\/trial\/[A-Za-z0-9_-]+)$/.exec(url);
    if (!match || !isIPv4(match[1]) || Number(match[2]) > 65535
        || !/^(10|127|192\.168|172\.(1[6-9]|2\d|3[01]))\./.test(match[1]))
        throw new Error('Use http://PRIVATE_IPV4:PORT/ota/trial/ID on a trusted LAN or loopback');
    const [, host, port, prefix] = match;
    const stat = statSync(file);
    if (!stat.isFile() || stat.size > 512 * 1024 * 1024)
        throw new Error('Expected a Kobo ZIP up to 512 MiB');
    const zip = readFileSync(file);
    const { target, tag, buildNumber } = inspect(zip, url);
    const path = '/test-builds/' + randomBytes(24).toString('hex') + '/Kobalt-' + target + '.zip';
    const offer = JSON.stringify({ source: 'upload', target, tag, buildNumber,
                                   size: zip.length, sha256: hash(zip), path });
    const server = createServer((request, response) => {
        response.setHeader('Cache-Control', 'no-store');
        if (request.method === 'GET') {
            if (request.url === path) {
                response.writeHead(200, { 'Content-Type': 'application/zip', 'Content-Length': zip.length });
                return response.end(zip);
            }
            // A beta 12 test build with LAN support requests uploads on Nightly.
            for (const qt of ['qt5', 'qt6']) {
                if (request.url === prefix + '/trial/' + qt || request.url === prefix + '/nightly/' + qt) {
                    response.setHeader('Content-Type', 'application/json');
                    return response.end(qt === target ? offer : '{"source":"none"}');
                }
            }
        }
        response.writeHead(404).end();
    });
    return { server, host, port: Number(port), target, tag, buildNumber };
}

if (import.meta.url === pathToFileURL(process.argv[1]).href) {
    try {
        if (process.argv.length !== 4)
            throw new Error('Usage: node tools/ota/serve.mjs TRIAL_URL KOBO_ZIP');
        const { server, host, port, target, tag, buildNumber } = trialServer(...process.argv.slice(2));
        server.listen(port, host, () => {
            console.log(`Serving ${tag} (build ${buildNumber}, ${target}) on ${host}:${port}. Press Ctrl-C to stop.`);
        });
    } catch (error) {
        console.error(error.message);
        process.exitCode = 1;
    }
}
