# SQLite record 往返示例

使用已安装的 Scoop 工具链和目标 C 编译器／SDK；SQLite 源码随驱动编译，无需安装系统 SQLite 开发包。项目准备见[仓库说明](../../README.md)。

在 `scoop-base-cones` 根目录使用 Scoop 0.1.0-alpha.2 及以上版本运行示例。工具链会自动调用行映射生成器。

```sh
scoop run --release -p scoop:scoop.db.sqlite --example records
```

[src/main.scoop](src/main.scoop) 创建独立内存库，在事务中写入普通 struct，再把查询 ResultSet 惰性映射为同一个类型，输出 `7: Ada (no note)`。所有资源在 EventLoop 退出前通过 useAsync 关闭，不创建文件。

record companion 用 `@GenerateWith("scoop.db", …)` 生成 `RowWriter<User>` 和 `RowReader<User>`。`@DbColumn(emitNull = true)` 使 note=None 写成显式 SQL NULL，满足第三个绑定参数。查询按另一种顺序返回列，读取器按名字还原 User。
