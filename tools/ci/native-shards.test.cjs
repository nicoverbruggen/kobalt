const assert = require('node:assert/strict')
const {partition} = require('./native-shards.cjs')

const tests = ['new', 'slow', 'fast', 'medium', 'other'].map(name => ({name}))
assert.deepEqual(partition(tests, ''), [[1, 3, 5], [2, 4]])
const history = 'slow 2 10\nmedium 1 7\nremoved 1 80\nfast 1 1\nother 1 NaN\n---\n'
assert.deepEqual(partition(tests, history), [[2], [1, 3, 4, 5]])
assert.throws(() => partition([], history))
for (let n = 2; n < 100; ++n) {
    const inventory = Array.from({length: n}, (_, i) => ({name: String(i)}))
    const times = inventory.map(({name}) => name + ' 1 ' + ((+name * 37) % 17)).join('\n')
    const groups = partition(inventory, times)
    assert(groups.every(group => group.length))
    assert.deepEqual(groups.flat().sort((a, b) => a - b), inventory.map((_, i) => i + 1))
}
