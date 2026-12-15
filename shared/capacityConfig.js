const path = require('path');

// The capacity test runs the engine flat out through one deep-book order file.
module.exports = {
    CAPACITY_FILE: path.resolve(__dirname, '../data/orders/capacity.bin'),
    CAPACITY_ORDERS: 3_000_000,
    CAPACITY_RUNS: 5,
};
