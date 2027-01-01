# Prime Sans

> ⚠️ **AI 生成 / 辅助创作：DeepSeek V4.1 Flash（未人工审查）**

从 HP Prime 固件提取的字体参考副本。

## 来源

```
PRIME_APP.DAT
└─ FAT16
   └─ PROGRAMS\MISC\ARMFIR.DAT      （8897536 字节）
      └─ 段表 {offset,size} × 82
         ├─ 段 79 = Prime Sans Bold（102 KB，606 字形）
         ├─ 段 80 = Prime Sans      （4.6 MB，51285 字形，含 CJK）
         └─ 段 81 = Prime Sans Mono （44 KB，618 字形）
```

- 段 80 文件内偏移 `0x40B124`，段大小 `0x466590`；前 28 字节为段头，
  其后为 TrueType 数据（sfnt，从 `0x40B140` 起）。
- 目录里的 `.ttf` 是参考副本；应用通过 `nb-freetype` 从
  `A:\programs\misc\armfir.dat` 按需读取，**不随应用分发字体**。
- 固件字体的直接调用接口未确认，需要绘制文字时用 `nb-freetype` 或
  `prime-unifont`（位图字模，不依赖固件）。

## 许可

字体来自 HP 固件，再分发前需确认固件许可（见仓库 `LICENSE-POLICY.md`，
包清单的 `license` 字段用 `HP-Prime`）。
