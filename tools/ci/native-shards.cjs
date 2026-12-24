// Plan once on the builder. All runners must use the same test inventory and
// timing history, even if a newer workflow finishes between their start times.
const fs = require('node:fs')
const assert = require('node:assert/strict')

function partition(tests, history, count) {
    assert(Number.isInteger(count) && count >= 1 && count <= tests.length, 'Invalid native shard count')
    const costs = new Map()
    for (const line of history.split('\n')) {
        const [name, runs, seconds] = line.split(' ')
        if (+runs > 0 && +seconds > 0 && Number.isFinite(+seconds))
            costs.set(name, +seconds)
    }
    const weights = tests.map(({name}, i) => ({name, index: i + 1, cost: costs.get(name) || 1}))
    weights.sort((a, b) => b.cost - a.cost)
    const groups = Array.from({length: count}, () => ({time: 0, tests: []}))
    for (const test of weights) {
        const group = groups.reduce((a, b) => a.time <= b.time ? a : b)
        group.tests.push(test)
        group.time += test.cost
    }
    return groups.map(group => group.tests)
}

if (require.main === module) {
    const {tests} = JSON.parse(fs.readFileSync('build/native-inventory.json'))
    const history = [1, 2, 3].map(n => {
        const file = 'build/costs-' + n + '.txt'
        return fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : ''
    }).join('\n')
    const groups = partition(tests, history, Number(process.env.KOBALT_TEST_SHARDS || 3))
    const shards = groups.map((group, i) => {
        const shard = i + 1
        const path = 'build/desktop-linux/shard-' + shard
        console.log('Native shard', shard, 'has', group.length, 'tests, longest estimate:', group[0].name)
        // -I selects tests by index. Parallel CTest uses the cost file for start order.
        const indices = group.map(test => test.index).sort((a, b) => a - b)
        fs.writeFileSync(path, '0,0,1,' + indices.join(',') + '\n')
        // Zero prior runs keep the estimate out of this run's measured times.
        const costs = group.map(test => test.name + ' 0 ' + test.cost)
        fs.writeFileSync(path + '.costs', costs.join('\n') + '\n---\n')
        return shard
    })
    if (process.env.GITHUB_OUTPUT)
        fs.appendFileSync(process.env.GITHUB_OUTPUT, 'shards=' + JSON.stringify(shards) + '\n')
}

module.exports = {partition}
