# scoop.tests:runtime

在测试持有待验证的值时调用 `exerciseHeap()`。包括 ARMv7 Linux 和 WASI 在内的 Immix 目标主动触发一次 GC，Wasm GC 在分配一组临时字符串后核对内容，回收时机由引擎决定。仅用于测试依赖。
