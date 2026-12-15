// Load the real bootstrap twice in isolated processes, with no device paths.
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { copyFile, mkdir, mkdtemp, readFile, rename, rm, symlink, writeFile } from 'node:fs/promises';
import { join } from 'node:path';

const [probe, build, bootstrap, core, target] = process.argv.slice(2);
const root = await mkdtemp(join(build, 'bootstrap-'));
const plugin = join(root, 'firmware/imageformats/libkobalt.so');
const parked = join(root, 'firmware/libkobalt.so.failsafe');
const current = join(root, 'releases/current');
const start = mode => execFileSync(probe, ['bootstrap', mode], {
    cwd: root, env: { ...process.env, TMPDIR: root }
});
try {
    await mkdir(join(root, 'firmware/imageformats'), { recursive: true });
    await copyFile(bootstrap, plugin);
    await mkdir(join(current, 'package/libraries'), { recursive: true });
    const data = await readFile(core);
    const entry = bytes => ({ size: bytes.length, sha256: createHash('sha256').update(bytes).digest('hex') });
    await writeFile(join(current, 'package/libraries/kobalt.so'), data);
    await writeFile(join(current, 'version'), 'v1.0');
    await writeFile(join(current, 'manifest.json'), JSON.stringify({
        format: 1, product: 'kobalt-kobo', tag: 'v1.0', target,
        files: { 'libraries/kobalt.so': entry(data), 'assets/manifest.json': entry('{}') }
    }));
    const settings = join(root, 'reader-settings.json');
    await writeFile(settings, '{"schema":1}');
    await symlink('missing', join(root, 'annotations'));
    start('failed');
    await assert.rejects(readFile(plugin), { code: 'ENOENT' });
    assert.equal(await readFile(settings, 'utf8'), '{"schema":1}');
    assert.deepEqual(await readFile(parked), await readFile(bootstrap));
    await rm(join(root, 'annotations'));
    await rename(parked, plugin); // Explicit Retry in Manage Mods.
    start('retry');
    assert.deepEqual(await readFile(plugin), await readFile(bootstrap));
    assert.equal(await readFile(join(root, 'userdata/settings.json'), 'utf8'), '{"schema":1}');
} finally {
    await rm(root, { recursive: true, force: true });
}
