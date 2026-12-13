// One count for each module instance: a document that imports this under
// two names its map points at the same address counts on one instance.
let count = 0;
export function bump() {
    return ++count;
}
