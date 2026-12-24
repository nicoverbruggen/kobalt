const assert = require('node:assert/strict')
const {partition} = require('./native-shards.cjs')

const tests = ['new', 'slow', 'fast', 'medium', 'other'].map(name => ({name}))
const indices = groups => groups.map(group => group.map(test => test.index))
assert.deepEqual(indices(partition(tests, '', 2)), [[1, 3, 5], [2, 4]])
assert.deepEqual(indices(partition(tests, '', 3)), [[1, 4], [2, 5], [3]])
const history = 'slow 2 10\nmedium 1 7\nremoved 1 80\nfast 1 1\nother 1 NaN\n---\n'
assert.deepEqual(indices(partition(tests, history, 1)), [[2, 4, 1, 3, 5]])
assert.deepEqual(indices(partition(tests, history, 2)), [[2], [4, 1, 3, 5]])
assert.deepEqual(indices(partition(tests, history, 3)), [[2], [4], [1, 3, 5]])
for (const count of [0, -1, 1.5, 6, NaN])
    assert.throws(() => partition(tests, history, count))
for (let n = 1; n < 100; ++n) {
    const inventory = Array.from({length: n}, (_, i) => ({name: String(i)}))
    const times = inventory.map(({name}) => name + ' 1 ' + ((+name * 37) % 17)).join('\n')
    for (let count = 1; count <= Math.min(n, 3); ++count) {
        const groups = partition(inventory, times, count)
        assert.equal(groups.length, count)
        assert(groups.every(group => group.length))
        assert.deepEqual(indices(groups).flat().sort((a, b) => a - b), inventory.map((_, i) => i + 1))
    }
}
