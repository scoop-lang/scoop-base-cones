# scoop.cbor 和 Rust ciborium 性能对比

在同一台 macOS ARM64 机器上分别运行 [Scoop](src/main.scoop) 和 [Rust](src/main.rs) 的 release 构建。两端接收相同的数据，运行前逐字节比对编码结果。测试关注单线程下处理一份完整数据的耗时。

## 复现

在仓库根目录运行以下命令，需安装 Scoop、Python 3 和支持 Rust 2024 edition 的 Cargo。首次构建会下载依赖。工具使用工作区内的 `scoop.cbor`，Rust 依赖由 [Cargo.lock](Cargo.lock) 固定。

```sh
scoop install scoop:scoop-codec-generator:0.1.0
python3 tools/cbor-bench/run.py --allocations
```

[运行脚本](run.py) 会校验两端每份数据解码后重编码的结果，以及复用缓冲区写入的有效字节。每项从一次开始，逐批加倍预热到一批至少 20 ms。接着以固定次数测量 9 批，取每批平均耗时的中位数。计时区间包含结果长度或字段采样，排除构造输入、进程启动、文件读写和跨实现比对。原始计时记录保存在 `target/cbor-bench/scoop-bench.txt` 和 `target/cbor-bench/cbor-bench.txt`。

## 样本与操作

- `integers` 是 4,096 个有符号 64 位整数，依次取 `i * 100003 - 200000000`，从 0 开始。
- `records` 是 256 条含整数 ID、中文名称、布尔值和 4 个有符号 32 位整数的记录。两端分别使用 Scoop 生成的 codec 和 Serde 派生实现。
- `tree` 把同一组记录表示为 `CborValue` 和 `ciborium::Value`。两者与 `records` 编码出的字节完全一致。
- `blob` 是一条 256 KiB 的 CBOR 字节串，内容为循环重复的 0 到 255。两端都用值树表示。

| 操作 | Scoop | Rust |
| --- | --- | --- |
| encode | `Cbor.encodeToBytes` 返回新的 `Array<Byte>` | `ciborium::into_writer` 写入新的 `Vec<u8>` |
| into | `Cbor.encodeInto` 复用 `MutableArray<Byte>` | `ciborium::into_writer` 复用可写切片 |
| decode | `Cbor.decodeFromBytes<T>` | `ciborium::from_reader` 并检查无尾随数据 |

`into` 预先按编码后的长度分配空间，不再复制出独立结果。`decode` 返回独立持有数据的值。Scoop 的类型解码从二进制输入直接读取字段，使用字节偏移量支持乱序和重复访问。Rust 的类型解码使用 Serde 的派生实现。两端都会检查输入是否恰好读完。

## 2026-12-20 实测

在同一台 macOS ARM64 机器上，分别用 Scoop 0.1.3 编译本轮优化前保存的 `scoop.cbor` 源码和优化后的源码，运行相同的 [Scoop 基准](src/main.scoop)。Rust 使用 rustc 1.100.1、ciborium 0.2.2 和 Serde 1.0.230。三个程序依次运行，四种样本在三个程序中生成的字节完全一致。上面的命令测量工作区当前实现和 Rust，表中的优化前数据来自本次保存的旧实现。

### 每份数据的处理时间

单位为微秒，越小越好。耗时比为优化后 Scoop 耗时除以 Rust 耗时，小于 1 表示 Scoop 在该项用时更短。吞吐量按编码后的字节数换算。反复处理相同的热数据会受 CPU 缓存影响，尤其是字节串。

| 样本 | 操作 | 字节数 | Scoop 优化前 | Scoop 优化后 | Rust | 耗时比 | Scoop MiB/s | Rust MiB/s |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| integers | encode | 20481 | 94.38 | 27.72 | 22.96 | 1.21× | 704.6 | 850.6 |
| integers | into | 20481 | 85.54 | 26.58 | 29.81 | 0.89× | 734.8 | 655.2 |
| integers | decode | 20481 | 160.27 | 26.86 | 36.23 | 0.74× | 727.3 | 539.1 |
| records | encode | 12876 | 85.65 | 71.24 | 14.11 | 5.05× | 172.4 | 870.1 |
| records | into | 12876 | 83.71 | 69.05 | 23.32 | 2.96× | 177.8 | 526.5 |
| records | decode | 12876 | 151.38 | 80.98 | 50.28 | 1.61× | 151.6 | 244.2 |
| tree | encode | 12876 | 41.11 | 34.52 | 23.14 | 1.49× | 355.7 | 530.7 |
| tree | into | 12876 | 39.51 | 33.30 | 28.65 | 1.16× | 368.7 | 428.7 |
| tree | decode | 12876 | 96.64 | 95.73 | 115.06 | 0.83× | 128.3 | 106.7 |
| blob | encode | 262149 | 40.67 | 39.84 | 3.39 | 11.76× | 6275.6 | 73815.5 |
| blob | into | 262149 | 3.32 | 3.30 | 3.19 | 1.04× | 75673.9 | 78476.4 |
| blob | decode | 262149 | 19.03 | 19.18 | 9.67 | 1.98× | 13034.5 | 25853.2 |

### Scoop 每次操作的分配量

使用 `--allocations` 会在计时结束后单独运行 Scoop 程序，通过 `SCOOP_GC_STATS=1` 读取运行时的 `allocated_bytes`。每个样本的每种操作分别执行 1 次和 257 次，用两次进程的分配量之差除以 256，抵消建样和校验等固定开销。结果包括输出数据和临时对象，单位为字节。该指标适合比较 Scoop 两版实现，不代表峰值内存，也没有测量 Rust 分配器。

| 样本 | 操作 | 优化前 | 优化后 | 降幅 |
| --- | --- | ---: | ---: | ---: |
| integers | encode | 414,112 | 41,304 | 90.0% |
| integers | into | 327,888 | 40 | >99.9% |
| integers | decode | 524,784 | 32,832 | 93.7% |
| records | encode | 326,656 | 132,792 | 59.3% |
| records | into | 280,832 | 86,968 | 69.0% |
| records | decode | 462,976 | 286,776 | 38.1% |
| tree | encode | 70,568 | 45,864 | 35.0% |
| tree | into | 24,744 | 40 | 99.8% |
| tree | decode | 270,456 | 270,408 | <0.1% |
| blob | encode | 524,560 | 524,480 | <0.1% |
| blob | into | 120 | 40 | 66.7% |
| blob | decode | 262,304 | 262,256 | <0.1% |

### 如何解读

- 数值数组的内置 codec 可直接写入定长头部，解码时直接填充结果数组。4,096 个 `Long` 的数据本身占 32,768 字节，解码总分配约 32,832 字节。
- 256 条类型化记录的编码耗时减少了 16.8%，解码耗时减少了 46.5%。编码时复用每层的临时空间和重复出现的短字段名。解码时省去了完整值树，但生成的 codec 仍需逐字段调用接口，嵌套数组也会使用通用集合编解码器。记录编码仍需 Rust 的 5.05 倍时间。
- 大字节串反复编码时，`encodeInto` 可省去输出分配和最终快照。本次 256 KiB 字节串复用缓冲区后用时 3.30 µs，Rust 用时 3.19 µs。返回新数组的路径仍然需要临时缓冲区和独立结果，两者耗时差距较大。
