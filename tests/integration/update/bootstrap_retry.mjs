// Load the real bootstrap in isolated processes, with no device paths.
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { copyFile, cp, mkdir, mkdtemp, readFile, rename, rm, symlink, writeFile } from 'node:fs/promises';
import { join } from 'node:path';

const [probe, build, bootstrap, core, target] = process.argv.slice(2);
const root = await mkdtemp(join(build, 'bootstrap-'));
const plugin = join(root, 'firmware/imageformats/libkobalt.so');
const parked = join(root, 'firmware/libkobalt.so.failsafe');
const current = join(root, 'releases/current');
const start = (mode, tmp = root, env = {}) => execFileSync(probe, ['bootstrap', mode], {
    cwd: root, env: { ...process.env, TMPDIR: tmp, ...env }
});
const refuses = { KOBALT_TEST_CORE_REFUSES: '1' };
const retry = async () => {
    await assert.rejects(readFile(plugin), { code: 'ENOENT' });
    assert.deepEqual(await readFile(parked), await readFile(bootstrap));
    await rename(parked, plugin); // Explicit Retry in Manage Mods.
    start('retry');
    assert.deepEqual(await readFile(plugin), await readFile(bootstrap));
};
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
    assert.equal(await readFile(settings, 'utf8'), '{"schema":1}');
    await rm(join(root, 'annotations'));
    await retry();
    const migrated = join(root, 'userdata/settings.json');
    assert.equal(await readFile(migrated, 'utf8'), '{"schema":1}');

    // Profile preparation succeeds, but a regular file cannot hold the private reader copy.
    start('failed', migrated);
    await retry();

    // A reader that loads but refuses to start, such as on unsupported firmware, can be retried too.
    start('refused', root, refuses);
    await retry();

    // The same for a reader that cannot be loaded at all.
    const library = join(current, 'package/libraries/kobalt.so');
    const manifest = await readFile(join(current, 'manifest.json'), 'utf8');
    const broken = Buffer.from('not a library');
    await writeFile(library, broken);
    const changed = JSON.parse(manifest);
    changed.files['libraries/kobalt.so'] = entry(broken);
    await writeFile(join(current, 'manifest.json'), JSON.stringify(changed));
    start('failed');
    await writeFile(library, data);
    await writeFile(join(current, 'manifest.json'), manifest);
    await retry();

    // An unreadable OTA image must return to the last release in this
    // process, with its profile and no authority to accept the candidate.
    const rollback = join(root, 'releases/rollback');
    await cp(current, rollback, { recursive: true });
    await cp(join(root, 'userdata'), join(rollback, 'userdata_backup'), { recursive: true });
    await mkdir(join(root, 'releases/.trial'));
    await writeFile(library, broken);
    await writeFile(join(current, 'manifest.json'), JSON.stringify(changed));
    start('retry', root, { KOBALT_TEST_RESTORED: '1' });
    assert.deepEqual(await readFile(library), data);
    assert.equal(await readFile(migrated, 'utf8'), '{"schema":1}');
    await assert.rejects(readFile(join(root, 'releases/.trial/attempt')), { code: 'ENOENT' });

    // Uninstall after either rename that moves the candidate out of the way.
    const trial = join(root, 'releases/.trial');
    const backup = join(rollback, 'userdata_backup');
    const receipt = join(root, '.initialized');
    for (const movedProfile of [false, true]) {
        await cp(current, rollback, { recursive: true });
        await cp(join(root, 'userdata'), backup, { recursive: true });
        await mkdir(trial);
        await writeFile(join(trial, 'attempt'), 'token');
        await writeFile(migrated, 'candidate');
        await rename(current, join(trial, 'failed-release'));
        if (movedProfile)
            await rename(join(root, 'userdata'), join(trial, 'failed-profile'));
        await writeFile(receipt, '');

        // A missing snapshot must leave the interrupted recovery available for Retry.
        await rename(backup, join(root, 'offline'));
        start('failed');
        const candidate = movedProfile ? join(trial, 'failed-profile/settings.json') : migrated;
        assert.equal(await readFile(candidate, 'utf8'), 'candidate');
        assert.equal(await readFile(join(trial, 'attempt'), 'utf8'), 'token');
        assert.deepEqual(await readFile(parked), await readFile(bootstrap));
        assert.equal(await readFile(receipt, 'utf8'), '');
        await assert.rejects(readFile(plugin), { code: 'ENOENT' });

        // Return the snapshot and retry the parked bootstrap with the marker still absent.
        await rename(join(root, 'offline'), backup);
        await rename(parked, plugin);
        start('refused', root, refuses);
        assert.equal(await readFile(migrated, 'utf8'), '{"schema":1}');
        assert.deepEqual(await readFile(library), data);
        await assert.rejects(readFile(join(trial, 'attempt')), { code: 'ENOENT' });
        await assert.rejects(readFile(receipt), { code: 'ENOENT' });
        await assert.rejects(readFile(plugin), { code: 'ENOENT' });
        await assert.rejects(readFile(parked), { code: 'ENOENT' });
        await copyFile(bootstrap, plugin);
        start('retry');
        assert.equal(await readFile(migrated, 'utf8'), '{"schema":1}');
    }

    // An explicit uninstall removes the bootstrap of a reader that no longer starts.
    await writeFile(receipt, '');
    start('refused', root, refuses);
    await assert.rejects(readFile(plugin), { code: 'ENOENT' });
    await assert.rejects(readFile(parked), { code: 'ENOENT' });
    await copyFile(bootstrap, plugin);

    // An explicit uninstall still removes the bootstrap even if the copy fails.
    // An unfinished update must not keep the installers from installing Kobalt again.
    await writeFile(receipt, '');
    await mkdir(join(root, 'releases/.trial'));
    await writeFile(join(root, 'releases/.trial/attempt'), 'token');
    start('failed', migrated);
    await assert.rejects(readFile(plugin), { code: 'ENOENT' });
    await assert.rejects(readFile(parked), { code: 'ENOENT' });
    await assert.rejects(readFile(join(root, 'releases/.trial/attempt')), { code: 'ENOENT' });
    await assert.rejects(readFile(receipt), { code: 'ENOENT' });
} finally {
    await rm(root, { recursive: true, force: true });
}
