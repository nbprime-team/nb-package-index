# nb-package-index/examples —— 真实应用

> 这里**只放用户会真正用的应用**（完整功能、错误处理、状态持久化、自我退出）。
> 单类 API 示例在 `toolchain/examples/`；工具在 `../tools/`；测试在 `../tests/`；
> 库演示在 `../library-demos/`；不稳定实验在 `../experiments/`（**不要装**）。

| 应用 | 行数 | 它做什么 | 持久化 |
|---|---|---|---|
| [`graph/`](graph/) | 235+ | 函数绘图器：sin/cos/x²/1÷x，平移缩放切函数 | `settings.txt`（函数/缩放/平移） |
| [`paint/`](paint/) | 148+ | 触摸画板：8 色 × 3 档笔头 × CLEAR | `settings.txt`（颜色/笔头） |
| [`cube3d/`](cube3d/) | 296 | 3D 线框世界：触摸拖动视角 | —— |

## 一条命令

```bash
make -C nbl        # 若需要共享库（本目录三个应用暂不用）
cd graph && make   # -> build/graph.hpappdir/
```
