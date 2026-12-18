// Plan once on the builder. Both runners must use the same test inventory and
// timing history, even if a newer workflow finishes between their start times.
const fs = require('node:fs')
const assert = require('node:assert/strict')

function partition(tests, history) {
    assert(tests.length >= 2, 'Expected at least two native tests')
    const costs = new Map()
    for (const line of history.split('\n')) {
        const [name, runs, seconds] = line.split(' ')
        if (+runs > 0 && +seconds > 0 && Number.isFinite(+seconds))
            costs.set(name, +seconds)
    }
    const weights = tests.map(({name}, i) => ({index: i + 1, cost: costs.get(name) || 1}))
    weights.sort((a, b) => b.cost - a.cost)
    const groups = [{time: 0, indices: []}, {time: 0, indices: []}]
    for (const {index, cost} of weights) {
        const group = groups[0].time <= groups[1].time ? groups[0] : groups[1]
        group.indices.push(index)
        group.time += cost
    }
    return groups.map(group => group.indices.sort((a, b) => a - b))
}

if (require.main === module) {
    const {tests} = JSON.parse(fs.readFileSync('build/native-inventory.json'))
    const history = [1, 2].map(n => {
        const file = 'build/costs-' + n + '.txt'
        return fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : ''
    }).join('\n')
    partition(tests, history).forEach((indices, i) => {
        console.log('Native shard', i + 1, 'has', indices.length, 'tests')
        // CTest -I accepts an empty range followed by explicit 1-based indices.
        fs.writeFileSync('build/desktop-linux/shard-' + (i + 1), '0,0,1,' + indices.join(',') + '\n')
    })
}

module.exports = {partition}
