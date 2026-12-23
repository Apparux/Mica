# 贴图原位选字调研（Live Text）

目标是在贴图上直接拖选并复制文字，同时保留原图外观、空白处拖动和无选区时复制图片的操作。本文记录两个开源项目的实现与 Mica 的接入建议。接入细节见[实施计划](live-text-plan.md)。

**建议采用 Umi-OCR 的字符范围选择方法，配合 scr-ocr 的自动识别和复制快捷键规则。** Mica 已能从 PP-OCR 获取字符中心位置，可直接在原图上绘制选区，无需引入 Qt 或 Electron。

| 行为 | Umi-OCR 截图预览 | scr-ocr 贴图 |
| --- | --- | --- |
| 文字层 | 收到识别结果后创建可见的只读文本框，可切换显示 | 图片打开后自动识别，透明文字可选 |
| 鼠标定位 | Qt 按拟合后的字体布局定位到字符 | 浏览器按缩放后的词框处理选择 |
| 复制部分文字 | 按首尾字符偏移截取 | 与选区部分相交的词也会整词复制 |
| 无选区复制 | 文字层的复制命令复制全部文字 | Ctrl+C 复制图片 |
| 阅读顺序 | 可在后处理中按多栏布局排序 | 沿用识别结果中的词序 |

## 源码目录与版本

本次下载目录为 `build/live-text-research/`。下文源码链接固定到调研时的提交，清理本地目录后仍可在线查阅。两个项目根目录的 [Umi-OCR 许可证](https://github.com/hiroi-sora/Umi-OCR/blob/83173efc4f4453b41223ea96d63d44534bf0505c/LICENSE) 和 [scr-ocr 许可证](https://github.com/qqubica/scr-ocr/blob/7ead7517fbdf1c7e6a9de90e3e9c673eb83c30dd/LICENSE) 均为 MIT。

```text
build/live-text-research/
├── Umi-OCR/
│   └── UmiOCR-data/
│       ├── qt_res/qml/
│       │   ├── TabPages/ScreenshotOCR/ScreenshotOCR.qml
│       │   └── Widgets/ImageViewer/
│       │       ├── ImageScale.qml
│       │       ├── ImageWithText.qml
│       │       └── TextBox.qml
│       └── py_src/
│           ├── ocr/tbpu/
│           │   ├── parser_multi_none.py
│           │   └── parser_tools/gap_tree.py
│           └── utils/utils.py
├── scr-ocr/
│   ├── main.js
│   └── result.html
├── analysis.md          本地调研笔记
└── check-copy.cjs       本地复制逻辑验证脚本
```

## Umi-OCR 如何选中部分字符

1. [ScreenshotOCR.qml 的 onOcrGet](https://github.com/hiroi-sora/Umi-OCR/blob/83173efc4f4453b41223ea96d63d44534bf0505c/UmiOCR-data/qt_res/qml/TabPages/ScreenshotOCR/ScreenshotOCR.qml#L171-L191) 显示原图，将识别结果交给 [showTextBoxes](https://github.com/hiroi-sora/Umi-OCR/blob/83173efc4f4453b41223ea96d63d44534bf0505c/UmiOCR-data/qt_res/qml/Widgets/ImageViewer/ImageWithText.qml#L24-L83)。每个块保存矩形、文字和末尾分隔符 `end`。[ImageScale.qml](https://github.com/hiroi-sora/Umi-OCR/blob/83173efc4f4453b41223ea96d63d44534bf0505c/UmiOCR-data/qt_res/qml/Widgets/ImageViewer/ImageScale.qml#L108-L112) 把叠加层挂到图片上，两者一起缩放和移动。
2. [TextBox.qml](https://github.com/hiroi-sora/Umi-OCR/blob/83173efc4f4453b41223ea96d63d44534bf0505c/UmiOCR-data/qt_res/qml/Widgets/ImageViewer/TextBox.qml#L23-L86) 用只读文本框拟合字号和字距。鼠标坐标经 `mapFromItem` 转为局部坐标，再由 `positionAt` 返回插入位置。字体拟合有误差时，选区可能偏离原图字形。
3. [鼠标事件](https://github.com/hiroi-sora/Umi-OCR/blob/83173efc4f4453b41223ea96d63d44534bf0505c/UmiOCR-data/qt_res/qml/Widgets/ImageViewer/ImageWithText.qml#L223-L270) 先判断是否落在文本框。空白处按下时交给图片处理。文字上按下时记录起点，拖动时更新终点。拖到框外时保留上一个有效终点。
4. [getIndexes 和 selectIndex](https://github.com/hiroi-sora/Umi-OCR/blob/83173efc4f4453b41223ea96d63d44534bf0505c/UmiOCR-data/qt_res/qml/Widgets/ImageViewer/ImageWithText.qml#L118-L167) 用“块编号、块内字符偏移”表示两个端点，按阅读顺序排好首尾。单块只选指定范围，跨块依次选首块后半段、中间整块和末块前半段。
5. [selectCopy](https://github.com/hiroi-sora/Umi-OCR/blob/83173efc4f4453b41223ea96d63d44534bf0505c/UmiOCR-data/qt_res/qml/Widgets/ImageViewer/ImageWithText.qml#L177-L222) 按相同端点截取字符串，跨块时插入原有的 `end`，再通过 [copyText](https://github.com/hiroi-sora/Umi-OCR/blob/83173efc4f4453b41223ea96d63d44534bf0505c/UmiOCR-data/py_src/utils/utils.py#L27-L28) 写入剪贴板。

例如，标题 `洛杉矶C.Pre CVM - Basic` 的字符范围 `[3, 8)` 对应 `C.Pre`。从位置 8 反向拖到位置 3，复制结果相同。

### 多栏图片为什么容易串行

如果按屏幕纵坐标排列三张并排的套餐卡片，从左栏标题拖到左栏内存时，选区可能包含另外两栏的标题。选区代码直接遍历文本块数组，因此需要先确定阅读顺序。

Umi-OCR 的[多栏无换行模式](https://github.com/hiroi-sora/Umi-OCR/blob/83173efc4f4453b41223ea96d63d44534bf0505c/UmiOCR-data/py_src/ocr/tbpu/parser_multi_none.py#L15-L29) 先预处理文本行，再由 [GapTree.sort](https://github.com/hiroi-sora/Umi-OCR/blob/83173efc4f4453b41223ea96d63d44534bf0505c/UmiOCR-data/py_src/ocr/tbpu/parser_tools/gap_tree.py#L19-L44) 分析空隙和分栏位置，构建布局树并遍历得到阅读顺序，最后计算块间分隔符。该策略取决于所选排版模式。

## scr-ocr 如何保留原图外观

- [自动识别](https://github.com/qqubica/scr-ocr/blob/7ead7517fbdf1c7e6a9de90e3e9c673eb83c30dd/result.html#L206-L223) 在图片解码完成或等待 1500 毫秒后启动，以先发生者为准。[main.js](https://github.com/qqubica/scr-ocr/blob/7ead7517fbdf1c7e6a9de90e3e9c673eb83c30dd/main.js#L454-L539) 调用 Tesseract.js，整理词框和每行的垂直范围。[默认语言](https://github.com/qqubica/scr-ocr/blob/7ead7517fbdf1c7e6a9de90e3e9c673eb83c30dd/main.js#L36) 是英语和波兰语。
- [renderTextLayer](https://github.com/qqubica/scr-ocr/blob/7ead7517fbdf1c7e6a9de90e3e9c673eb83c30dd/result.html#L340-L405) 将原图坐标换算成显示坐标，按词创建绝对定位的透明 `span`，用 `scaleX` 让文字宽度贴合词框。浏览器负责拖选，[样式](https://github.com/qqubica/scr-ocr/blob/7ead7517fbdf1c7e6a9de90e3e9c673eb83c30dd/result.html#L124-L132) 控制高亮。
- [键盘事件](https://github.com/qqubica/scr-ocr/blob/7ead7517fbdf1c7e6a9de90e3e9c673eb83c30dd/result.html#L255-L270) 在无选区时复制图片。有选区时，[copy 事件](https://github.com/qqubica/scr-ocr/blob/7ead7517fbdf1c7e6a9de90e3e9c673eb83c30dd/result.html#L414-L442) 按词序重建文本。同一行的词之间加空格，跨行根据间距加入一个或两个换行。部分命中也会写入整个词，导致高亮范围和复制内容可能不一致。

## Mica 接入建议（调研阶段）

| 现有位置 | 建议 |
| --- | --- |
| [ocr_daemon.c](../src/ocr/ocr_daemon.c) 的 `ocr_picture` 和 `ocr_run` 调用处 | 现有贴图识别会复制文字或打开面板。增加仅返回识别结果的异步请求，打开贴图时不改剪贴板。校验返回数组长度，按贴图标识和图片版本丢弃过期结果。 |
| [ocr.h](../src/ocr/ocr.h) 的 `OcrLine.quad`、`OcrOut.centers` 和 [privacy.c](../src/shared/ocr/privacy.c) 的 `boundary` | 现有 GUI 只在局部隐私打码时请求字符位置。贴图识别可开启 `locate_chars`，沿阅读方向取相邻中心的中点作为边界。位置按 UTF-16 代码单元存储，应避免切开代理对和组合字符。Windows OCR 缺少中心位置时可按测量字宽估算。 |
| [pin.c](../src/pin/pin.c) 的鼠标和键盘消息 | 优先处理边缘缩放，再判断文字命中，空白处保留拖动。将鼠标坐标反算到原图，缩放时复用缓存。高亮和复制共用同一选区。无选区时保留 Ctrl+C 复制图片。 |

## 已验证的行为和限制

在现有本地调研目录运行 `node check-copy.cjs`，脚本提取两个固定提交的复制函数，模拟选区和剪贴板。五项断言均通过。下表记录实际输出，其中 `\n` 表示换行。

| 用例 | 输出 |
| --- | --- |
| Umi-OCR 正向选择标题位置 3 到 8 | `C.Pre` |
| Umi-OCR 反向选择位置 8 到 3 | `C.Pre` |
| Umi-OCR 从第三块反向选到第一块，保留换行和空格 | `Basic\n内存 1GB` |
| scr-ocr 部分命中一个词 | `Basic` |
| scr-ocr 模拟三个独立的中文单字词框 | `洛 杉 矶` |

另用三列三行的模拟矩形验证了 `GapTree.sort`。横坐标为 1046、1686、2326，纵坐标为 746、854、933，每框 460 × 32 像素。按行输入后得到逐列顺序。这部分调研只覆盖第三方项目的复制函数和模拟排版。Mica 自身的验证方法见[实施计划](live-text-plan.md)。

## 重新获取源码

`build/` 被 Git 忽略。以下 PowerShell 命令从 Mica 仓库根目录运行，适用于两个目标子目录均不存在的情况。仅恢复第三方源码，本地笔记和验证脚本不会随上游仓库下载。

```powershell
$root = 'build/live-text-research'
$umi = "$root/Umi-OCR"
$scr = "$root/scr-ocr"
git init $umi
git -C $umi remote add origin https://github.com/hiroi-sora/Umi-OCR.git
git -C $umi sparse-checkout set --no-cone '/UmiOCR-data/' '/LICENSE' '/README.md'
git -C $umi fetch --depth=1 --filter=blob:limit=1000k origin 83173efc4f4453b41223ea96d63d44534bf0505c
git -C $umi checkout --detach FETCH_HEAD

git init $scr
git -C $scr remote add origin https://github.com/qqubica/scr-ocr.git
git -C $scr fetch --depth=1 origin 7ead7517fbdf1c7e6a9de90e3e9c673eb83c30dd
git -C $scr checkout --detach FETCH_HEAD
```
