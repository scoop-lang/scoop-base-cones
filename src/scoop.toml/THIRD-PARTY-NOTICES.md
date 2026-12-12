# 第三方与上游材料

本库的序列化容器合同与实现参考 [Scoop](https://github.com/scoop-lang/scoop) 的 `scoop.json` 后端，并使用 Scoop core / std 的公开接口。Scoop 的 MIT 版权声明保留在本仓库 `LICENSE-MIT` 中。

TOML 格式依据 [TOML v1.1.0](https://toml.io/en/v1.1.0)。测试脚本通过 Go 获取并运行 [toml-lang/toml-test v2.2.0](https://github.com/toml-lang/toml-test/tree/v2.2.0)，该项目使用 MIT 许可；测试数据与 Go 工具源码不复制进本仓库，依赖自带的许可仍适用。
