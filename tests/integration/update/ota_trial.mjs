import assert from 'node:assert/strict';
import { execFile } from 'node:child_process';
import { createHash } from 'node:crypto';
import { once } from 'node:events';
import { mkdir, mkdtemp, rm, writeFile } from 'node:fs/promises';
import { join } from 'node:path';
import { promisify } from 'node:util';
import { trialServer } from '../../../tools/ota/serve.mjs';

const run = promisify(execFile);
const [probe, build] = process.argv.slice(2);
const dir = await mkdtemp(join(build, 'local-trial-'));
const base = 'http://127.0.0.1:8080/ota/trial/example';
const tag = 'v1.0-nightly.42';
const file = join(dir, 'reader.zip');
const current = join(dir, '.adds/kobalt/releases/current');
const library = 'libraries/kobalt.so';

try {
    await mkdir(join(current, 'package/libraries'), { recursive: true });
    await writeFile(join(current, 'version'), tag);
    for (const [target, encoding] of [['qt5', 'ascii'], ['qt6', 'utf16le']]) {
        const reader = Buffer.from(base + '\0', encoding);
        const sha256 = createHash('sha256').update(reader).digest('hex');
        await writeFile(join(current, 'package', library), reader);
        await writeFile(join(current, 'manifest.json'), JSON.stringify({
            product: 'kobalt-kobo', format: 1, tag, buildNumber: 42, target,
            files: { [library]: { size: reader.length, sha256 } },
        }));
        await run('cmake', ['-E', 'tar', 'cf', file, '--format=zip', '.adds'], { cwd: dir });
        assert.throws(() => trialServer(base.replace('127.0.0.1', '0.0.0.0'), file), /PRIVATE_IPV4/);
        assert.throws(() => trialServer(base + '-other', file), /different OTA URL/);
        const { server, host, port } = trialServer(base, file);
        assert.equal(host, '127.0.0.1');
        assert.equal(port, 8080);
        try {
            server.listen(0, host);
            await once(server, 'listening');
            // The updater must receive the original ZIP even if the build replaces it.
            await writeFile(file, 'replaced');
            const check = async (qt, installed) => {
                const args = [String(server.address().port), qt.slice(-1), tag, '--trial'];
                const env = { ...process.env, KOBALT_TEST_INSTALLED_BUILD: String(installed) };
                return (await run(probe, args, { env })).stdout.trim();
            };
            assert.equal(await check(target, 41), tag + ' Kobalt-' + target + '.zip');
            assert.equal(await check(target, 42), 'current');
            assert.equal(await check(target === 'qt5' ? 'qt6' : 'qt5', 41), 'current');
            const origin = 'http://' + host + ':' + server.address().port + '/ota/trial/example/';
            const offer = channel => fetch(origin + channel + '/' + target).then(r => r.json());
            assert.deepEqual(await offer('nightly'), await offer('trial'));
        } finally {
            server.close();
        }
    }
} finally {
    await rm(dir, { recursive: true, force: true });
}
