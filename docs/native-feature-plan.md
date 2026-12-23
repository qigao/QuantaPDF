# QuantaPDF：功能规划重置

日期：2026-11-03。本文是当前设计与功能清单；旧 issue 阶段和旧架构规范转为历史记录。

## 决策

1. **Fail fast or let it fail。** 功能调用或脚本遇到真实错误就结束并传递原因。
   不吞错，不伪造成功，不修复后重试，不切换后端/工具链继续运行。
2. **任何代码和脚本都不需要防御式编程。** 删除重复检查、宽容包装、恢复分支、
   环境探测和预防性框架。PDF 语法解析由一个责任边界完成；资源释放由所有权完成。
3. **没有任何 API/ABI 需要兼容。** 可以直接改名、删函数、改结构、改枚举、改所有权。
   同一次修改更新当前头文件、实现、仓库调用方与测试，不增加兼容层。
4. **围绕 PDF 功能开发。** 不再把每一种固定绘制顺序拆成一个阶段、一条私有 route、
   一个“继续拒绝”的验收门禁。现有渲染、字体、几何和测试成果按实际用途复用。
5. **历史成功不等于完整产品覆盖。** 重置时的 69 项 native 测试和已合并代码是事实，
   不是要求永远保持 69 项，也不是所有公开 API、任意 PDF 或发布包均已验收。

## 事实基线

- master：`c68b89346aa2e3f01cd4c17daeee6aea7cdbd3b0`。
- [master CI #2407](https://github.com/qigao/QuantaPDF/actions/runs/41626185987)：
  Linux Release、Linux ASan/UBSan、macOS ARM64、Windows LLVM-MinGW 各 69/69，
  Windows 当前导出检查通过。
- [#607](https://github.com/qigao/QuantaPDF/pull/607) 的反向 sibling Bitmap/receipt
  增量已通过 PR CI，但尚未合并，不能计入 master 功能。
- qpdf 文档操作、编辑、Composer、文本提取等已有代码；当前顶层 CMake 只注册
  `tests/native`。旧 `tests/CMakeLists.txt` 中的完整 SDK 回归没有因此自动获得验收。
- 重置时已打开文档持有 qpdf 对象，而 native page bridge 又交出原始字节并由 Source
  重新解析；带非空密码的 render view 被拒绝。下述 A1 增量消除了这条重复路径。
- 现行公开版本号、`struct_size`、V1/V2/V8/V9/V10 等标记和导出基线仍在代码中；
  本次重置取消其兼容义务，实际代码清理由 A1 完成，本文不声称已经删除。

## A1 当前实现增量

#609 已合并为 `0eb5101f666d6dacde29b4eca45f22b16709699b`；独立 master
[Native CI #2413](https://github.com/qigao/QuantaPDF/actions/runs/41751809313) 通过。
这是本次继续开发的基线，不能代替后续 HEAD 的测试。

- Native renderer 直接借用已打开、已解密的 qpdf Document 和所选 Page，
  Source 不再重开原始文件；已删除字节/password view、版本化 Page/Bitmap bridge
  和重复的私有 facade。独立原件 Source 测试仍可自行打开一次文档。
- Page 持有 Document 引用；调用方 close Document/drop Context 后 Page 仍可渲染。
  Source IR 独立持有图像/字体数据，完成的 Bitmap 独立持有像素和 Context。
- `quantapdf_render_options` 使用当前完整字段，已删除 `struct_size` 协商；
  渲染调用链不再选择 V8/V9/V10，也不再重复检查 UserUnit。
- 加密多页、实际对象/资源变更、释放顺序、错误传播、完整 RGB 验收位于
  `quantapdf.native_opened_document`，复用现有 native 测试可执行文件。
- Page 的原始 `/Contents` 现在由 qpdf 直接拼接、解密、解码和解析；
  已删除 Source 自行拼接的 decoded bytes 和空 qpdf 内容文档。
  RAW、Flate、ASCIIHex、ASCII85、RunLength、filter array/chain，以及不同编码的
  多内容流已通过独立 RGB 用例；这不是 Image XObject codec 的扩展。
- 公开渲染不再将 4 个内容流或 64 KiB 当作页面准入上限。显式内部调用方的流数
  预算在 qpdf 内容解析前核对，解码字节预算由 qpdf 的 contentSize 回调在解释前核对；
  该字节预算不宣称限制 qpdf 解码缓冲区的瞬时内存。
- `quantapdf.native_content_streams` 验证 144 次公开 RGB 输出、1/3/17 个流、
  跨流 q/Q、AES-256、资源释放和错误传播；`quantapdf.native_content_stream_oom`
  在同一打开的文档上验证 48 次真实 qpdf 遍历分配失败、192 次 Source 发布分配失败，
  以及 144 项 N/N−1 字节/流数/操作数预算检查，复用现有两个测试可执行文件。
  六组旧 64 KiB padding 拒绝用例已改为 72/96/144 DPI 的完整 RGB 等价对照；
  其他未实现绘制、几何及资源错误用例保留。
- Source 只保留 `quantapdf_qpdf_page_to_ir`：接收已打开 Document、所选页和实际工作预算。
  头文件与实现改为 `qpdf_page_ir.h/.cpp`；16 个字节式/版本化/私有样例入口、
  V1–V10 策略矩阵和历史能力开关已删除。测试通过当前 Document 打开一次，使用同一
  Page 入口；不再以“旧版本必须拒绝新能力”作为验收。
- 页面预算不含旧 `max_pdf_bytes`，不再按 2 MiB 文件总大小拒绝已打开文档。
  内容流用例包含明文与 AES-256 的大于 3 MiB 文档，仍核对全部 RGB、释放顺序、
  实际 qpdf 遍历/Source 发布失败与页面工作预算。
- 两次 Image 绘制现在可分别处于 Clip 内和实际 Q 恢复后的 GS0；使用同一顺序 C11
  合成器，不增加绘制 route。测试核对当前 IR 资源归属、逐个 Source 分配失败、
  错误 GS 绑定的空输出，以及 72/96/144 DPI、Rotate/Crop/选页后的完整公开 Bitmap。
- 三个未注册的 PDFium 时代 Source 版本隔离测试与其旧注册已删除。有价值的单/双
  Image、Q 恢复、Image+Path 和混合顺序原件在现有 native 测试中验证当前输出。
- 其他 API 的尺寸协商，以及固定内容/绘制顺序、字体、几何、预算和 DPI 限制尚待
  A1/A2 后续清理。此处删除的是历史接口准入，不声称通用有序 Scene 或完整 PDF 渲染完成。
- Composer 的 graphics-state 与 soft-mask options 改为当前完整记录，删除两者的
  `struct_size`、V1/V2/V3 尺寸宏和按尺寸丢弃 Clip/SMask 引用的兼容读取分支；
  SVG 的 path/group/use 调用方和当前仓库测试同步更新。其他 Composer 记录尚未清理。
  `quantapdf.native_composer_state` 在现有公开测试可执行文件中验证实际写出/重开后的
  alpha、blend、Clip、Alpha/Luminosity mask、变换、共享与逐页资源关系，以及
  builder 失败传播和 Context/Page/Bitmap 生命周期。无 mask 的 opaque/Clip 文字验证
  12 次完整 RGB；其余 24 次明确返回 native UNSUPPORTED。另验证 SVG 的四种
  mask 写出与明确拒绝；这些字典可写出，不表示 A5 透明度渲染已经完成。
- Path/Clip options 与 dash pattern 同样改为当前完整记录，删除三类尺寸字段、
  12 个 V1–V4 尺寸宏、Path 的版本化 GS/paint/transform 读取和逐字段复制包装。
  Path 变换在 Composer 接受操作时只归一化一次；SVG、barcode、qpdf writer、Source
  发布和 C11 raster 直接消费当前字段，不再以记录版本决定是否应用真实资源/变换。
  `quantapdf.native_composer_geometry` 在现有公开测试可执行文件中验证 8 个重开页资源图、
  18 次完整独立 RGB（含 AES-256、选页、72/96/144 DPI 与 owner 释放），以及曲线、
  combined paint、Clip、GS、fill/stroke gradient、dash 的真实写出与 6 次明确 native 拒绝。
  调用后改写 commands、dash 和 gradient 输入，仍核对写出值；当前 state 用例的 Clip
  也改由真实变换定位，保留原 RGB。该增量验收时，纯 Fill 经过 8-bit alpha 再合成，有与直接
  n/16 相差一个色阶的边缘；下述 A2 增量统一 opaque Fill 的合成，复杂 paint 渲染仍未完成。

- Image options 改为当前 `fit` 与 `graphics_state_id` 完整记录，删除尺寸字段、四个
  V1/V2 尺寸宏、按尺寸忽略 GS 的读取函数和逐字段复制包装；Composer、Source、
  当前 C11 Scene 与保留的底层 Image/Clip 消费者直接读取真实字段，仓库调用方同步。
- `quantapdf.native_composer_image` 复用现有公开测试可执行文件，验证 72 个实际写出/
  重开的共享 Image 资源图、144 次独立完整 RGB，以及 72 次透明 Image 明确 native
  拒绝。覆盖横/竖 RAW Raster 的 CONTAIN/COVER/STRETCH、实际矩阵、COVER 的
  目标框 Clip、变换 GS Clip 和 Q 恢复后的第二次 Image，含 AES-256/错误密码、
  反向选页和 Document/Page/Context 释放后保留 Bitmap。调用后改写 Raster、Clip
  commands 和 Image options，仍核对序列化资源和全部 RGB；非法 fit/GS 不增加输出绘制。
  Raster 及其他记录的尺寸字段仍待清理，透明 Image 写出不表示 A5 渲染完成。

## A2 当前实现增量：动态 q/Q 状态

- 开发基线为 #610 合并后的 `a3c91f0f0f42e5f0b352e172ae4fa04182de3409`，
  独立 [master CI #2415](https://github.com/qigao/QuantaPDF/actions/runs/41759120463)
  四配置各 72/72；这份历史结果不代替本增量的精确 HEAD 验收。
- Fill/Image 内容解释器用一个动态栈帧保存 CTM、填充/描边颜色、Clip 身份和当前解释的
  描边参数，替代三个必须同步的并行 vector；Q 一次恢复该帧。G 的黑白颜色在实际
  解析位置记录，删除 TeXample 识别后的颜色补记，保留原件的完整像素验证。已删除这条解释器上
  16 层 q/Q 和 512 token 的准入检查，普通状态序列不再受其限制。
- 当前路径保留在内容解释器中，q/Q 不保存或清空它；构建路径中途可以保存/恢复
  CTM 和颜色，后续线段按各自出现时的 CTM 冻结，最终 paint 使用恢复后的颜色。
  合法的 w/J/j、M/d、G/RG/K 与 opaque gs 也不再因为路径尚未绘制而被拒绝。
  原有相应用例改成正常 Fill 的完整 RGB 对照；非法值、未实现 paint 仍直接失败。
- 真实原件覆盖 2/16/17/257/4097 层、长状态序列、三个不同编码的 Contents、
  AES-256、继承 Resources、第二页选择、Clip 内外的 Fill/Image，以及首次绘制后
  再增长状态栈，以及未绘完路径中途发生实际栈扩容。公开 Bitmap 在 72/96/144 DPI 核对全部 RGB，并在原始 owner 释放后复核。
- 每个实际 vector 扩容位置和每个 IR 发布分配位置都注入失败；失败保留 NOMEM，
  不发布 IR。内容字节/流数/绘制预算继续按实际工作核对。多余 Q、未闭合 q、
  非法 cm 和晚到未实现操作仍使整个页面失败且不发布 Bitmap。七组旧 token 超限
  拒绝用例改为 21 项完整 RGB 等价对照，跨流 512/513 token 边界也按实际像素验收。
- 这是通用内容状态的第一项实现。该增量之后仍有四笔 C11 固定容器与精确顺序分类；
  下述后续增量消除无 Clip Fill/Image 的操作数和顺序限制。

### A2 顺序 Fill/Image 增量

- 无 Clip 的 opaque Fill/RAW Image 按实际出现顺序发布一个独立持有资源的 IR。
  已合并 PATH-only、Image-only、恰好一笔各类和混合发布函数；不再按这些组合选择
  不同发布规则，不再为了混合顺序重新分配已发布的操作数组。
- 设备投影与 C11 编译集合均按实际操作数分配，geometry 在最终地址构建和释放。
  删除四元素绘制/资源数组，以及限制 Image ID/小数图层位置的机器字位图；资源
  可达性在 C11 编译边界线性检查。显式内部操作预算仍生效，公开调用不再固定四笔。
- 同一 C11 source-over 合成器持有最终图像与当前图层，逐层合成后立即释放图层。
  Source payload、投影、集合、保留几何、mask scratch 和输出都计入原有 ledger。
  每个真实分配失败直接传播 NOMEM，不发布部分 IR、receipt 或 Bitmap。
- `quantapdf.native_ordered_paints` 在真实原件上比较 360 次全部 RGB：
  1/4/5/17/65 笔 Fill/Image/混合、重叠顺序、72/96/144 DPI、Rotate 0/90、
  UserUnit 1/1.25、AES-256、继承资源和第二页。Bitmap 在 Document/Page/调用方
  Context 释放后继续核对；晚到缺失资源、未实现操作和语法错误均原样失败。
- `quantapdf.native_ordered_paints_oom` 在同一已解密 qpdf Document 上逐个拒绝
  Source 发布分配；在当前 C11 链上逐个拒绝投影/集合/几何/输出分配，核对空输出、
  不变的 IR 和资源释放。内容、操作数、源/目标像素及实际峰值内存按 N/N−1 验证，
  第 65 个 Image 资源仍必须可达。复用现有两个可执行文件和原有 CI。
- Text 内部状态机及其固定组合、Clip 图与绘制组合限制、一般路径/Stroke、原始
  整数坐标准入、三个 DPI，以及边数/采样/像素预算仍未消除。此增量不代表任意
  页面、一般 Clip/Text 绘制序列或完整 PDF SDK 已经实现。

### A2 顺序 Text/Fill 增量

- 以 #612 合并后的 master `6f05a03caae219c584a44a41013201c858874bea` 为基线；
  独立 [master CI #2419](https://github.com/qigao/QuantaPDF/actions/runs/41770973296)
  四配置各 76/76，Windows 导出通过。该历史结果不能代替本增量 HEAD 的验收。
- 无 Clip、无 Image 的 Text/矩形 Fill 保留全部原始顺序、颜色及 text-show 分组。
  Source 的四笔检查、BT 前四笔前缀检查，以及整页 64 字形检查已删除。
  Text 内核把固定 68 元素展开数组改为按实际矩形/字形数分配的临时借用视图，
  完成唯一几何编译后释放；存储计入同一页 ledger，分配失败保留 NOMEM。
- 继续使用原有字体解码、原始轮廓和 C11 4×4 覆盖/整数混色，不引入 Text 的
  Bitmap 中间层，不改变原有彩色字形和多次绘制的舍入结果。当前头文件、内部
  回调名称和仓库测试同步；不为原来的数量限制增加兼容分支或组合专用 route。
- BT 后 q/Q 的 Text 图形状态栈与 Source Clip 身份栈按实际容器增长，不再以
  16/128 层拒绝。测试验证 4097 层后恢复字体大小、字符间距及填充颜色；
  同一解释器的文字观察也使用动态状态栈，12 次公开提取验证恢复后的三个字符；
  深层 q 内设置的 text matrix 在 Q 后继续生效，独立于恢复的图形状态。
- `quantapdf.native_ordered_text` 比较 156 次独立解析式 RGB：原始 Roboto `l`
  的四个 on-curve 点形成已知矩形，直接计算覆盖与混色。覆盖 1/4/5/17/69 笔
  Text/Fill、单次 Tj/TJ 的 69 字形、BT 前大量 Fill、深层状态恢复、三个 DPI、
  AES-256、多编码 Contents、继承资源、第二页和独立 Bitmap 生命周期；
  晚到缺失字体、Stroke、未闭合 BT 及多余 Q 不发布 Bitmap。
- Text 解释器工厂直接返回状态和独立 owner；构造、consume、finish 共用一次错误
  转换，避免构造期的 UNSUPPORTED 被外层错误改报为 BACKEND。
- 该增量验收时 Source 与 C11 命令预算为 4096（后续动态 Fill 增量移除公共
  C11 快照总量门槛，字体解释器限制仍在）。BT 前的矩形在 Text 解释器入口累计，
  超额前缀在 IR 发布前失败；发布函数只复制已验证轮廓和实际所有权。
  边数/采样/像素预算不变；glyph/paint 数量增加仍必须满足这些实际工作预算。
- `quantapdf.native_ordered_text_oom` 在同一已解密 qpdf Document 上穷举实际
  状态栈增长和 IR 发布失败，并穷举 C11 临时展开/几何/输出分配失败。
  核对不变 IR、空 receipt/输出、独立 RGBA、预算 N/N−1 及原 owner 释放。
- Text/Image 和含 Clip 的 Text 仍走现有固定组合；一般 Clip 图、多个字体、
  一般路径/Stroke、Text 的页面变换和 DPI/颜色支持仍未完成。
  这是 Text/Fill 动态容器与顺序功能的独立增量，不代表完整通用 Text/Clip 场景。

### A2 顺序 Text/Fill/Image 增量

- 基于 #613 合并后的 master `f60bb59f862f2d6d94e6eb432ad94173a03d9ba8`；
  独立 [master CI #2421](https://github.com/qigao/QuantaPDF/actions/runs/41780611481)
  四配置各 78/78。这份历史结果不代替本增量精确 HEAD 的验收。
- 无 Clip 的 opaque Text、矩形 Fill、RAW/Flate DeviceRGB/DeviceGray Image
  按实际顺序使用一个 Source 发布函数和一个 C11 几何 owner。原始字形轮廓、
  矩形与 Image 的真实放置边界进入同一绘制序列；Image 按 4×4 几何覆盖和像素中心
  最近邻取样，直接按 n/16 混入当前像素。Text 不再先输出灰度 Bitmap 再转 alpha。
- 删除两类无 Clip 固定组合的 Source 发布函数、prepared route 和私有编译入口；
  当前头文件、实现、调用方与测试同步，不保留兼容包装。Image 描述符与几何被
  编译 owner 快照，RAW 字节借用外层 Source IR 的独立资源 owner；输出像素独立持有。
- 未使用的 Font/XObject 别名与 ExtGState 字典不再作为无 Clip 场景的准入错误。
  额外 Fill、重复 Image、多个彩色 text show 和六种交错顺序正常绘制。缺失 XObject
  在责任解析器保留 FORMAT；未实现语义直接传播 UNSUPPORTED。
- 源像素按发布资源计一次，完整物理放置面积、真实边数、每个访问的采样测试及
  临时展开/保留几何/输出内存均进入同一页 ledger。重用不可变几何时按第一次实际
  采样工作预留，累计新的放置和采样；达到预算立即失败，不重置或恢复账本。
- `quantapdf.native_ordered_scene` 比较 300 次独立解析式完整 RGB：六种顺序、
  1/5/17/33/65 个 Image、69 字形、空 text show、非原色 Text/Fill/2×2 Image、
  分数放置与跨页边界、RAW/Flate Gray/RGB、三个 DPI、129/4097 层 q/Q、AES-256、
  三种编码的 Contents、继承资源和第二页。Document/Page/调用方 Context 释放后
  复核全部 Bitmap；八项晚到错误不发布输出。
- `quantapdf.native_ordered_scene_oom` 在同一已打开并解密的文档上逐个拒绝
  实际状态栈增长与 IR 发布分配，穷举当前 C11 五处分配失败；逐字节检查 IR 不变、
  空 receipt/输出、独立 RGBA，以及内容/操作数/源像素/完整放置/边数/采样/峰值
  内存的 N/N−1。第 65 个资源必须可达；重复执行累计收费，超限不发布结果。
  复用现有两个可执行文件和四配置 CI，不增加 installer/consumer 工程。
- 一般 Clip 图仍使用已有受限编译路径；通用路径/Stroke、字体类型、任意仿射 Image、
  Text 页变换与三个 DPI 以外的支持仍待实现。该增量未提高当时的 4096 命令、
  512 边、8M 采样预算；后续动态 Fill 增量移除公共命令门槛。本增量不代表完整 PDF SDK 已完成。

### A2 单根 Clip 的有序文字场景

- 基于 #614 合并后的 master `52453d02d5517be6c76bc1b9da695519a8d5c440`；
  独立 [master CI #2423](https://github.com/qigao/QuantaPDF/actions/runs/41791611009)
  四配置各 80/80。该历史结果不代替本增量精确 HEAD 的验收。
- 包含 Text 的页面可将原有 Source 已冻结的单根 W/W* 叶子，绑定到任意顺序和数量
  的 Text、矩形 Fill、opaque RAW/Flate RGB/Gray Image。每笔 paint 保存真实身份；
  Q 恢复后可以继续文字、Fill、Image，不再要求三笔固定顺序或恰好第四笔红色 Fill。
  无 Image、空 text show、空 Clip、Clip 从未用于 paint 的原件也按实际语义处理。
- 单根场景使用已有 ordered Source 发布器与一个 C11 几何 owner。根 Clip 只编译
  一次，每笔字形/Fill/Image 在同一组 4×4 子采样上与自己的 Clip 相交，再直接
  按 n/16 混入当前像素。删除根 Clip 与恢复后第四笔的独立 Source 发布器、
  prepared route、分类器、私有 V5 编译入口及已无调用的分支，更新当前头文件与测试。
- 字形、Clip、状态绑定和 Image 描述符在编译时快照；RAW 分配仍由外层 Source
  owner 保护。测试在编译后破坏调用方操作、Clip、GS 和 Image 描述符，核对两次
  完整输出与累计收费，第三次超过放置预算后立即失败。输出在 owner 释放后仍有效。
- 单根场景不再划分 Text/Fill/Image 的固定工作份额。源像素计一次，真实编译边、
  访问的采样、完整物理 Image 放置、临时展开/保留几何/mask/输出统一计入原有
  ledger，N/N−1 使用当前实际工作。旧测试由当前预算入口重新准备，不修改失配的
  prepared 内部副本来模拟准入；真实分配失败保留 NOMEM，失败不发布 IR/receipt/Bitmap。
- `quantapdf.native_ordered_clip` 对比 264 次独立解析式完整 RGB：W/W* 矩形、
  梯形、空 Clip，六种绘制顺序，0/1/5/17/33/65 个 Image，69 字形与空 show，
  根 Clip 内外的非原色文字/Fill/2×2 Image，三个 DPI，129/4097 层 q/Q，
  Clip 未被使用的真实恢复，AES-256、多编码 Contents、继承资源、选中第二页和
  Bitmap/Context 生命周期。八项晚到真实错误保持空输出。
- `quantapdf.native_ordered_clip_oom` 复用同一已解密 qpdf Document，穷举
  216 个实际栈增长、458 个 Source C 发布、40 个 C11 分配失败，及 88 项工作/内存
  预算边界；另核对末尾 Image 和 Clip/GS 的错误绑定、非法资源与不可达资源。
  复用现有两个可执行文件、LLVM/LLVM-MinGW、ccache 和四配置 CI。
- 历史单根独立字形 mask/完整 RGB 原件保留。其期望改为每个字形直接在当前颜色上
  进行 n/16 混色，反映删除中间 8-bit alpha 层后的正确舍入；两个 Clip 的现有路径
  保留原来的独立像素证据。合法的外层 q、未使用资源、额外 Fill 和反向恢复顺序
  改为成功验收，真实不支持语义仍立即失败。
- 两个 Clip 的固定组合、一般 Clip 图、BT 后新 Clip 定义、其余内容解释分段，以及
  纯 Fill/Image Clip 的固定组合仍待后续收敛；一般路径/Stroke、更多字体、任意页
  变换与 DPI 也未完成。现有命令、边数、采样和像素预算未提高，不代表完整 SDK。

### A2 统一 opaque 场景与覆盖合成

- 基于 #618 合并后的 master `d70848d76a8c860fa93c10016bf9f685ade2e5f8`；
  独立 [Native CI #2429](https://github.com/qigao/QuantaPDF/actions/runs/41819545301)
  四配置各 84/84。这是历史基线，不能代替本增量精确 HEAD 的验收。
- 当前已发布的 opaque Fill/Image/Text 场景共用一个 C11 几何 owner、一个工作 ledger
  和最终表面。普通 Path 使用原有 4×4 几何采样，字形保留原始轮廓的精确采样；每笔
  paint 使用自身 GS 指向的 Clip 叶集合，依原始顺序直接 n/16 混色。反向共边统一从
  同一端点计算交点，避免 96 DPI 下两条三角形轮廓的采样缝，独立矩形 RGB 对照通过。纯 Fill 不再先
  量化为 8-bit alpha；添加空文字不会改变其他 paint 的边缘像素。
- 删除两个 Clip 的三笔 Text/Fill/Image 正序、反序和 compound 专用 V5 编译入口、
  准备阶段的精确三笔/矩形分类器及对应 route；现有 sibling/Intersection 图直接进入
  同一场景编译器。反向 Image/Fill/Text 原件也能通过公开 Bitmap，逐 DPI 比较独立 RGB。
  #607 的旧固定反向 profile 方案仍未合入；本实现直接复用 master 已有原件和轮廓资产。
- 单根 Clip 的普通 Fill/Image 与包含 Text 的场景使用同一有序发布规则，支持实际 Q
  恢复后的继续绘制和未观察 Clip；不再要求出现 BT 才能使用已有的小数矩形或动态 paint
  容器。C11 按实际可见绘制范围计采样工作，不再为这些场景按图层均分总预算。
- `quantapdf.native_scene_parity` 复用现有公开可执行文件，验证 480 次完整解析式 RGB：
  有/无空文字、1/5/17/65 次 Image 加 Fill、W/W* 矩形/polygon/空 Clip、真实 Q 恢复、
  72/96/144 DPI、AES-256 与错误密码、第二页、Document/Page/Context 释放及 Bitmap
  保留；6 个晚到语法/资源/未实现 Stroke 错误不发布 Bitmap。现有 Source/C11 分配失败、
  峰值字节与操作/边/采样/源/目标像素 N/N−1 用例按当前一 owner 路径验收，保留真实错误。
- 此增量没有完成一般 Clip 图：Source 的双 Clip 解释/发布仍有顺序和数量分类，当前
  C11 Clip 容器仍为 4 叶/7 节点，准备资源表仍至多 3 个状态。含 Stroke 的页面沿用
  已有描边几何及 join 边界；一般 Stroke、BT 后定义 Clip、任意 affine、字体/颜色/codec、
  页面几何与 DPI 支持仍待 A2–A5。所有 A1–A7 总项继续开放。

### A2 动态 Fill 路径命令

- 普通单轮廓 Fill 的 `m/l/c/v/y/h` 在同一 Source 动态 vector 中解释一次，
  原始 cubic 与 shorthand 归一化后的命令直接进入已有 C11 Scene。删除 8/9 条
  paint 命令准入；没有为长路径增加 profile、入口或解析器。
- C11 保留几何的命令池本来按实际数量分配，现在移除公共准备/Scene/快照累计的
  4096 条门槛，使用原有溢出检查和真实保留字节计账。零长度边不消耗边预算，
  但其原始命令仍保留并计内存；真实边数、采样、像素与峰值字节预算继续生效。
- `quantapdf.native_path_commands` 在现有公开可执行文件中核对 840 次完整独立 RGB：
  重复绕行的非零/奇偶填充、line/cubic/v/y、Clip、Q 恢复，超过 16,000 条命令，
  72/96/144 DPI、三个不同编码的 Contents、AES-256/错误密码、第二页及
  Document/Page/Context 释放后的 Bitmap。10 项晚到语法/资源/未实现操作和
  实际边预算错误不发布 Bitmap；原曲线用例还比较长短等价轮廓经 Clip/页面变换后的全部 RGB。
- `quantapdf.native_path_commands_oom` 复用现有 Source/OOM 可执行文件，逐次拒绝
  实际路径 vector 扩容、IR 发布和 C11 分配。核对 NOMEM、空 IR/receipt/输出、
  源 IR 不变，以及字节/流/操作/边/采样/像素/峰值内存 N/N−1；编译后改写包括
  长路径尾部在内的调用方命令与绑定，输出仍使用深拷贝，最后独立于 Source owner 保留。
- 该增量之后，多轮廓 Fill、一般 Stroke、Clip 自身的短轮廓限制及双 Clip 固定顺序发布仍未完成。
  Text 解释器的 4096 命令和字形采样器的 1024 交点限制仍在；本增量不将其
  当作 Fill 限制重新引入，也不声称 A2 已完成。沿用现有工具链、缓存和四配置 CI。

### A2 多轮廓 Fill 与隐式闭合

- Source 用同一个动态路径记录多个轮廓；下一次 `m/re` 在原始起点闭合前一条
  非退化轮廓，最终 `f/f*` 一次发布完整 paint。沿用同一 C11 flatten/winding/采样和
  合成器，不逐轮廓合成，保留孔洞、岛、重叠奇偶关系、分离轮廓及 signed `re`。
- 删除两轮廓/剩余九条命令的构建准入、`ten_wstar_candidate` 和 returned-rectangle
  特判；普通闭合可直接用 CLOSE 替换冗余的返回起点 LINE，曲线控制点保持不变。
  `n` 丢弃全部当前轮廓。现有短 Clip 在轮廓几何符合当前规则时也接受第一条轮廓
  的隐式闭合；Clip 的九条/嵌套矩形十条及固定组合发布限制仍然存在。
- `quantapdf.native_multi_contour_fill` 复用已有公开可执行文件，核对 2028 次完整
  独立 RGB：2/3/17/65/128 条轮廓、非零与奇偶、正反向/重叠/分离的矩形和三角形、
  line/cubic/v/y、显式/隐式/返回起点闭合及 signed `re`、多个 Clip、Q 恢复、三个 DPI、
  多编码 Contents、AES-256、第二页和释放原 owner 后的 Bitmap。包含密集 even-odd
  与相交 Clip 的新 Context/Document 重用压力检查，以及 10 项原子失败。
- `quantapdf.native_multi_contour_oom` 通过 440 次 vector 扩容失败、176 次 Source
  发布失败、112 次 C11 分配失败和 224 项 N/N−1；包括密集 even-odd/相交 Clip、
  长命令尾部快照、不可变 IR、空失败结果与独立像素生命周期。原 840 次单轮廓
  RGB 和原路径故障用例继续保留。旧拒绝按实际新行为改为完整 RGB/RGBA 对照。
- 最初验收时，12×12 页的 `1 1 m 5 1 l 1 5 l h` 在 96 DPI 的对角线上出现
  浮点投影/采样边界差异；当时矩阵采用可精确投影的坐标，保留 layout 3 作为原始
  反例。另记录了一次未稳定复现的密集 even-odd/相交 Clip 差异。这些历史观察
  继续保留；下述增量修正已稳定复现的数值缺陷，并验证测试输入竞争。
- 多字体、一般 Stroke、退化轮廓、BT 前后解释分段、一般 Clip 图与任意 affine/DPI
  等条目继续开放。本增量不改变工具链、缓存、CI 期限或创建 installer/consumer 工程。

### A2 覆盖坐标与测试输入隔离

- 96 DPI 原始反例在修正前稳定返回 R=179，独立参考为 217。Scene 的 Path、Clip
  与 Image 几何现在统一使用每物理像素三个覆盖单位，72/96/144 DPI 对应每点
  3/4/6 单位；4×4 采样点与几何端点处于同一格点，不再先舍入为 4/3 像素端点。
  曲线容差随单位换算，绘制边界、图像采样、尺寸及工作/内存预算仍按物理像素
  计量，原始 glyph mask 使用原采样器。没有 epsilon 补丁、按轮廓启用的例外或新 renderer。
- 独立参考改为整数有理数采样谓词，不从 native 输出生成参考。新
  `quantapdf.native_path_boundaries` 验证 1152 次完整 RGB：原反例、正反方向、
  c/v/y、三种闭合、多个 Clip、三个 DPI、AES-256、选页及 owner 释放；对应 OOM
  用例验证 60 次路径扩容失败、28 次 Source 发布失败、16 次 C11 分配失败和
  32 项 N/N−1。原 2028/840 次 RGB、Scene Image/Text 和全部旧用例继续运行。
- public 测试原来共用 `native-standalone-smoke.pdf`。三个原有用例以 `-j3` 同时
  执行时，已捕获到打开字节与各自刚生成的 PDF 不同（包括 65 轮廓用例和一个
  两轮廓用例读到 65 轮廓文档）；这是可复现的测试输入竞争。现在按 CTest 用例
  隔离文件名，并在打开后、原 Document/Context 释放后的每次 render 前核对字节。
  相同并行对照由 1/3 变为 3/3；新增 parity 压力用例验证 576 次独立 RGB。
- 历史单次差异未保存当时实际打开的字节，不能断言每个历史像素都由上述竞争
  导致，也不将重跑通过写成 native parity 修复。当前可复现的输入竞争与 96 DPI
  数值反例均有修正前后对照；失败时保存原件、实际打开的字节和 RGB 供追踪。
  临时 C11 trace 与专用 replay 入口已移除，测试不重新打开另一套 PDF 解析器。
  原始观察、捕获的 authored PDF/RGB 与并行对照记录保存在
  `docs/conformance/native-parity-observations-2026-11-04.json`；错误输出不作为测试 golden。
- 本地 LLVM Release **93/93，131.84 s**；ASan/UBSan **93/93，265.10 s**。
  本地 ptrace 环境关闭 leak，默认 leak 与平台结果仍须核对精确 HEAD 的云端 CI。
  这不是任意 DPI/affine、完整 Stroke 或通用 Clip 图的完成声明。

### A2 单根 Clip 的动态路径几何

- 单根 `W/W* n` 直接保留当前动态路径的全部非退化轮廓和绕行；删除 Source
  的九条命令/两个轮廓准入及发布时的嵌套矩形十条特例。原始路径的解释、隐式闭合、
  q/Q 与定义时坐标仍由同一内容解释器处理，IR 独立拥有命令和 winding rule。
- 沿用现有 C11 Scene 的动态命令快照、flatten、Clip 采样和直接 n/16 合成。
  没有新增 API、profile、route、兼容层或解析器，也没有提高实际边数/采样/像素/
  峰值字节预算。长零长度边保留命令并计内存，不增加覆盖或虚构边数。
- `quantapdf.native_clip_paths` 复用公开测试可执行文件，验证长绕行、1/2/3/17/65
  条轮廓、孔洞/岛/重叠/分离、非零/奇偶、line/cubic/v/y、显式/隐式闭合和 signed re，
  包括 8192 条零长度命令；948 次完整 RGB 逐字节核对独立有理数参考，另核对
  10 项原子失败。
  覆盖 72/96/144 DPI、多编码 Contents、AES-256/错误密码、第二页、q/Q 后独立
  绘制和 Document/Page/Context 释放后的 Bitmap；晚到语法/资源/未实现操作及真实
  边数超预算仍须空输出失败。
- `quantapdf.native_clip_paths_oom` 复用 Source/OOM 可执行文件，逐个拒绝实际
  vector 扩容（312 次）、IR 发布（132 次）与 C11 分配（80 次），核对 NOMEM、
  空 IR/receipt/像素以及不可变源，执行 160 项预算边界检查。
  字节/流/操作/边/采样/像素/峰值内存执行 N/N−1 检查；释放 qpdf/input owner、
  改写包括长尾在内的 Clip 命令和 GS 绑定后，编译快照及独立 RGBA 仍有效。
- 首轮 PR CI 的 ASan 在原有 2028 次多轮廓矩阵中触及 45 秒期限，余下测试未执行；
  该轮不作通过记录。矩阵现按 2/3/65 轮廓分为现有可执行文件的三个 CTest 项，
  保留全部 2028 次 RGB 与其他控制/压力场景，各项仍为 45 秒，没有延长期限或自动重跑。
- 此增量是单根 Clip 几何的扩展。双 Clip 的短叶/固定发布、通用 nested/sibling
  图、BT 后 Clip 定义、退化路径与一般 Stroke、任意 affine/DPI 仍开放；不表示 A2 完成。

### A2 Fill 的闭合、当前点与零面积路径

- 普通 Fill 解释段与 C11 路径状态同步遵循闭合语义：`h` 保留原起点为当前点，
  重复 `h` 不增加边，后续 `l/c/v/y` 从该点开始新的子路径。Source 保留实际 CLOSE
  与后续命令，不插入另一套解析或按图形组合选择 route；`v` 的第一控制点直接继承
  已暂存的当前点，不重新应用后来变化的 CTM。依据为 PDF 32000-1:2008 的表 59，
  以及 [PDF Reference 1.7 §4.4](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/pdfreference1.7old.pdf)。
- 普通 Path 的端点与 cubic 控制点使用同一有限四分之一点坐标包络，不再要求
  完整 Media 页面的点位于可见页内。曲线保留实际页外控制点，C11 在采样时裁剪
  可见覆盖；没有先夹紧或改写曲线，也没有扩大 C11 的坐标/实际工作预算。
- MOVE-only、单线、单个 cubic、零宽/高 `re` 与被后续 `m` 替代的空子路径可闭合；
  `f/f*` 聚合所有轮廓的真实 winding，零面积子路径不产生颜色。空路径的 `f/f*`
  没有保留绘制；C11 删除在 Fill/Clip 间切换空几何准入的多余参数，直接按 winding
  处理。实际命令、边、采样、像素与内存预算继续生效。一般 Stroke 与
  Clip 的固定组合/短轮廓分类没有借此宣称完成。
- `native_empty_subpaths`、`native_close_current_point`、`native_continued_subpaths`
  复用现有公开测试可执行文件，分组保持各项 45 秒期限；以独立矩形有理数参考核对
  完整 RGB，覆盖非零/奇偶、c/v/y、正反绕行抵消、隐式新子路径、空 f/f*、Clip、q/Q、
  h 后改变 CTM、三个 DPI、多编码 Contents、AES-256/错误密码、第二页及 Document/Page/Context
  释放后的 Bitmap。真实单 cubic 的例子完整包围原始矩形 Clip，核对其内部实际覆盖，
  不把 renderer 输出当作 golden，也不声称任意曲线边缘的精确像素一致性。
- 原四分之一点非矩形 Clip 拒绝已升级：直边梯形与原始 glyph mask 的逐样本
  有理数参考比较完整 RGB，曲线 Clip 与等价的平移构建/恢复 CTM 原件比较全 RGB。
  后者是几何等价验证，不宣称任意曲线边缘的解析像素一致性；真实前后绘制顺序保留。
- `native_path_state_oom` 复用 Source/OOM 可执行文件，拒绝实际 vector 扩容、
  IR 发布和 C11 分配，核对空失败结果、不可变 IR、预算 N/N−1、释放 qpdf/input
  owner 与改写命令后的深快照。含长命令尾部、退化前缀和单 cubic Fill。
- 旧 signed re 的零面积/跨 Media 拒绝升级为独立有理数全 RGB；完整 Media 下的
  页外控制点、零面积 Clip 交集与不同作用域中的重复 h 升级为完整像素对照。
  原 cubic Fill 的页外 c/y 与等价平移构建比较，h 后 c/v/y 与显式新 MOVE 比较，
  完全位于视口外的曲线核对白页；覆盖两种 winding、UserUnit、旋转与三个 DPI。
- BT 后路径仍待统一解释，一般 Clip 图、Stroke、任意 affine/DPI 继续开放。
  本轮本地工具链被工作区维护清理，未宣称本地编译或运行通过；验收使用现有
  LLVM/LLVM-MinGW 四配置 CI、ccache 和依赖组织，不建立工具链探测或 consumer 工程。

### A2 BT 前后的普通 Fill 路径

- `page_content_reader` 保留唯一的普通路径 owner 和解释函数；文字 reader 直接传入
  原始 qpdf 操作数及当前 CTM/颜色/Clip，不重放 token、不重开 PDF。BT 前后使用同一
  m/l/c/v/y/h/re/f/f*/n 构建、闭合与发布，路径对象与文字对象按实际顺序交错，逐段冻结 CTM。
- 删除文字 reader 的矩形构造、pending rectangle、Fill 发布回调及前缀复制；文字
  paint 仅持有字形。页面的 Fill、Text、Image 各自独立索引，由同一个顺序发布循环
  形成现有 C11 Scene。原双 Clip 文字场景也复用该发布循环，删除其重复的三笔复制。
- Fill 与 Clip 命令不再占用文字的 4096 字形命令额度；原路径 vector、工作 ledger
  和溢出检查负责实际存储/工作。字形 4096 命令及其余字体限制仍存在，未宣称 A3 完成。
  空 BT/ET 无须字体或实际 show，不产生绘制。描边接入后，晚到错误用例改用尚未支持的标记内容点 MP。
  文字对象不嵌入未完成的路径对象；该语法错误仍拒绝整个页面。
- 普通 re 在 BT 前后都使用 C11 的有限坐标范围，包含 signed/零面积和小数矩形；
  删除按 Text 前缀/第八点精度选择的准入。一般 m/l/c/v/y 仍保留四分之一点范围，
  非轴对齐 CTM、任意 DPI、BT 后一般 Clip 定义和 Clip 图仍待后续实现。
- 复用现有公开及 Source/OOM 可执行文件，新增三组真实完整 RGB 与两组故障测试。
  含原始字形、Image、Fill 六种顺序、任意路径前后的真实 Text、多个轮廓、h 后继续、
  空/零面积路径、单 cubic 的 Clip 内部覆盖、8,000 条以上命令、跨流和三个 DPI，
  AES-256/错误密码、选页及 Context/Document/Page 释放后的 Bitmap。
  拒绝每次实际扩容、Source C 发布和 C11 分配，核对 N/N−1、深快照、不可变输入、
  空失败输出与真实资源/语法/未实现操作的传播。
- 本轮沿用 LLVM/LLVM-MinGW、ccache 与现有 CI；本地工具链已被维护清理，未宣称
  本地编译或运行通过。此处描述待精确 HEAD 验收的实现，不能替代完整 CI 结果。
- 历史 HEAD `6936dbbc` 的 CI #2451：普通配置在长小数双 Clip 原件上误用单 Clip
  分类断言，ASan 在合并的 744 次文字路径 RGB 矩阵触及 45 秒期限；该轮未通过。
  双 Clip 原件保留其独立全 RGB 和双叶检查，并按新增原件核对 39 个延迟释放 Bitmap。
  原 744 次 RGB 按 line/cubic/v/y/h 后继续分为五项，各项仍为 45 秒，覆盖不减少。
- Source/OOM 的旧 Fill 前缀字形额度拒绝改为 819/820/821 笔完整顺序场景，在释放
  qpdf owner 后核对三个 DPI 的全部 RGBA；实际操作预算少一笔仍拒绝。长小数
  compound/reverse Clip 原件保留其双叶/GS 关系、逐个 Source 分配失败及独立 RGBA。

### A2 普通路径的小数坐标：当前开发增量

- 已验收起点为 #625 的 `5350d42c`，tree `d4d763830081453356474bb72e782fd8dba3e76a`；
  [CI #2456](https://github.com/qigao/QuantaPDF/actions/runs/41963822510) 四配置各 110/110。
  此快照仍为 Draft、未合并；本节增量须以新的精确 HEAD CI 验收。
- m/l/c/v/y/re 的端点和控制点使用同一个定义时 CTM 投影及有限 C11 坐标包络。
  删除按 re 切换的 `rectangle_staging` 和普通路径四分之一点准入；沿用动态命令、
  flatten、采样及实际工作预算。Image placement、页面盒/UserUnit、一般 affine/DPI、
  通用 Clip 图、Stroke 和字体限制尚未在本增量解决。
- 复用公开和 Source/OOM 可执行文件，新增小数 Fill/Clip 两项公开测试和两项故障测试，
  仍为 45/40 秒。1/8 和 1/10 点位移、3/65 轮廓、长零长度命令、f/f*、m/l/c/v/y/h、
  单根 Clip、三 DPI、AES-256/选页及 Bitmap 生命周期逐字节对照独立有理数参考。
- 原 744 次真实文字路径 RGB 保留，并增加对应的 744 次小数路径 RGB，仍按五组运行。
  Source 栈/路径扩容、C 发布、C11 分配失败、N/N−1、不可变 IR 与长尾深快照覆盖小数路径。
  旧小数三角形/曲线拒绝升级为完整 RGB 的平移构建等价，并保留真实越界、非法语法和
  未实现操作拒绝；曲线等价检查不宣称任意曲线边缘的解析像素证明。

### A2 首次 Clip 定义跨越 Text：当前开发增量

- 已验收起点为 #625 的 `3a81083c`，tree `322cdd2d5642a345b9c3691daceb525d2e13f304`；
  [CI #2458](https://github.com/qigao/QuantaPDF/actions/runs/41971599631) 四配置各 114/114。
  该历史快照仍为 Draft、未合并；本节增量须由新的精确 HEAD CI 验收。
- 首次 W/W* 与 n 在 BT 前后使用相同路径构建、CTM 冻结、隐式闭合和动态 Clip 发布。
  每笔 Text/Fill/Image 记录当时的 Clip 身份：此前绘制保持原身份，定义后的绘制使用
  新 Clip，Q 恢复后继续使用保存的身份；定义后未使用的 Clip 不制造绘制或资源引用。
- 复用现有公开/Source-OOM 可执行文件，新增两项 CTest，期限仍为 45/40 秒。
  714 次独立全 RGB 对照覆盖六顺序、空 BT/ET 后与真实字形后定义、W/W*、空 Clip、
  m/l/c/v/y/h、65 轮廓、8192 零长度段、构建 CTM 经 Q 恢复、无 Image、深 q/Q、
  三 DPI、多编码 Contents、AES-256/错误密码、选页和 Bitmap 生命周期。
  Source 实际栈/路径扩容、C 发布与 C11 分配失败、N/N−1、不可变 IR 和编译后改写
  长 Clip 命令的深快照验证同一入口；保留 late 语法、资源、未实现 paint 的原子失败。
  三份旧的“绘制之后定义但未使用 Clip”拒绝（37/54/70）升级为历史 glyph golden 与
  独立几何合成的三 DPI 完整 RGB，已有绘制不会追溯套用新 Clip。
- 本增量仅覆盖单根 Clip 的定义位置；旧双叶 sibling/intersection 组合仍有准入限制。
  通用 nested/intersecting/sibling Clip 图、一般 affine/DPI、Stroke 与字体能力继续开放。

### A2 动态 Source Clip 图：历史开发增量

- 已验收起点为 #625 的 `fe674f02`，tree `405f7b8939dbea34b31df27144199493bb507c3b`；
  [CI #2461](https://github.com/qigao/QuantaPDF/actions/runs/42004930578) 四配置各 116/116。
  该历史快照仍为 Draft、未合并；本节增量须由新的精确 HEAD CI 验收。
- 每次 W/W*/n 将原始路径和当前父 Clip 身份追加到动态 owner；q/Q 保存、恢复实际身份。
  Clip 身份贯穿文字 handoff 和每笔 paint，使用当前 Clip ID 类型，取消八位身份。
  删除固定双叶、sibling/reverse/compound、特定三笔顺序及重复 Clip 栈；普通 Text/Fill/Image
  共用一个发布循环。仅发布绘制观察到的节点和祖先，并保留每个原始叶子的轮廓与规则。
- 复用公开/Source-OOM 可执行文件，新增四组公开像素测试和一组故障测试，仍为 45/40 秒。
  660 次完整 RGB 覆盖三、四叶 nested/sibling/fan-out/mixed 图、六种 paint 顺序、实际
  Roboto 字形、RAW Image、Fill、空叶、定义 CTM、65 轮廓、8192 零长度段、257 个未使用
  定义之后的真实身份、深 q/Q、三 DPI、多编码 Contents、AES-256/选页和 Bitmap 生命周期。
  Source 定义/路径/状态扩容、C 发布、C11 malloc、N/N−1、不可变 IR 和编译后改写整个
  Clip 图的深快照均使用实际入口。宽身份场景的重复短路径取首/中/末故障，其余分配
  类别及核心场景按实际分配逐次注入。
- 34 份旧 TTF 拒绝升级为 90 次独立 glyph-mask/有理数 RGB、12 次明确的曲线/文字
  构建几何等价，以及 102 个三 DPI detached Bitmap；Source 也执行完整 RGBA 并核对
  IR 不可变及输出生命周期。纯图形的旧固定状态/叶数/绘制顺序拒绝改为逐笔独立
  Paint 几何或明确的曲线几何等价，不使用新输出生成 golden；实际私有预算 N/N−1、
  错误操作数、资源和未实现 paint 仍拒绝。准备阶段的状态位库存量与既有七节点闭包
  一致；C11 四叶、七节点数组容量未变。
- 既有 714 次 deferred Clip RGB 按原始顺序矩阵 432 次和长路径/深栈/内部覆盖 282 次
  分为两项 CTest；8 个错误检查仍在顺序矩阵执行，所有像素及生命周期检查保留。
  每项仍为 45 秒，Source/OOM 仍为 40 秒；没有放宽超时或减少矩阵。
- 此历史快照的 C11 Scene 仍限四个可达叶子、七个节点，未提高固定数组容量。五叶嵌套图能发布
  Source IR，但 native 准备明确拒绝且不发布像素。动态 native 图、一般 Stroke/CTM/DPI、
  页面坐标和字体能力继续开放。旧拒绝会按实际语义升级，历史失败保留。

### A2 动态 C11 Clip 图：当前开发增量

- 已验收起点为 #625 的 `3e3ad5b5`，tree `baaac5de7bcfca252cff2c89fbe82eb7549a26a2`；
  [CI #2472](https://github.com/qigao/QuantaPDF/actions/runs/42029198798) 四配置各 122/122。
  本节开发增量须由新的精确 HEAD CI 验收，仍为 Draft、未合并或发布。
- 普通有序 Scene 的 Clip 叶记录与每节点叶集按实际数量分配，冻结在同一个编译 owner。
  叶集使用可跨多个 64 位字的位集；交集按拓扑次序合并，paint 保留自己的冻结根。
  准备阶段以实际状态、节点与叶数核对完整引用闭包，不再使用七位状态或节点库存量。
  Clip 记录、位集、路径命令均计入实际内存账本；采样计入访问的位集字和 Clip 边测试。
  原有显式 Stroke/Text 内核保留自身有界合同，普通 Scene 不再经过四叶／七节点数组。
- 既有五叶拒绝升级为三 DPI 完整独立 RGB。新增 204 次公开 RGB，覆盖 5/9/17/33/65
  个叶子、超过七个观察状态、nested/sibling/fan-out、空叶、三种命令写法、加密选页和
  detached Bitmap；最后一个叶子确实改变像素，额外核对截断第二个位集字会改变参考。
- 新增独立 Source/OOM 项覆盖 5/9/17/65/129/257 个叶子、最多 513 个节点及五个位集字。
  验证实际扩容、C 发布、全部 C11 malloc、内存/边/采样/Image/操作预算 N/N−1、IR 不变，
  以及编译后改写全部路径、成员、状态根与操作身份仍得到相同 RGBA。宽图重复短路径
  和 C 发布取首/中/末故障，5/9/17 叶核心场景逐次注入；公开项仍为 45 秒，OOM 为 40 秒。
- 公开 512 边与 8M 工作预算未提高，129/257 叶使用私有 2048 边预算验证动态容量。
  一般 Stroke/CTM/DPI、页面坐标和字体能力继续开放；本地只做静态检查，不运行 Native。

### A2 普通 Scene 整数 DPI：当前开发增量

- 已验收起点为 #625 的 `d755bd97`，tree `54682072b98ae8f16e8b0b1afba651f1f416b42e`；
  [CI #2473](https://github.com/qigao/QuantaPDF/actions/runs/42035053233) 四配置各 124/124。
  本节须由新精确 HEAD CI 验收，仍为 Draft、未合并或发布。
- 普通 Source Scene 接受正整数 DPI，移除 72/96/144 三档枚举。设备规划仍按原始十进制
  端点和整数 DPI 精确 ceil 分配；像素、内存、边及采样预算继续约束实际工作。
  空白页使用同一个 Scene。低 DPI 的页尺寸按实际像素预算判断，不再将点数与像素数比较。
- Path、Clip 和 Image 使用每像素 72 个内部单位，端点直接乘整数 DPI；Image 最近邻
  取样及物理页面边界也在这一坐标中比较。保持同一个 4×4 采样／合成内核，曲线容差
  仍以像素为单位；原字形 mask 保持自己的精确 DPI 采样。
- 复用现有公开可执行文件，新增低／高 DPI 两项：1/23/71/73/110/113/120/150/300 DPI
  共 288 次独立全 RGB，另有 24 次显示 quarter-turn、非方形空白页、加密／错误密码、
  多编码 Contents／第二页和 detached Bitmap。混合页同时覆盖真实字形、RAW Image、
  Fill、多根 Clip、空叶，以及越过右／下物理边界的绘制；独立有理数参考裁掉 ceil 缓冲区的
  外部采样点，并直接选择原始图像 texel，不能用新输出生成 golden。
- 新 Source/OOM 项在原文档销毁后，以 1/23/73/113/150/300 DPI 执行 24 次完整 RGBA、
  实际 C11 malloc 逐次故障、IR 不变、内存／操作／边／采样／Image／像素 N/N−1。
  设备规划器另验证 600 DPI、原始小数端点、UserUnit、四个方向及精确像素预算。
  公开／OOM 期限仍为 45/40 秒。保留真实非整数／越界／非有限请求、预算失败的原子结果。
- 非整数 DPI、一般页面盒／坐标、Image 仿射采样、通用 Stroke 和字体能力继续开放；
  旧显式 Stroke 内核仍保留各自的 DPI 合同。本地仅静态检查，不运行 Native。

### A2 小数页面上的普通文字 Scene：当前开发增量

- 已验收起点为 #625 的 `eee846ee`，tree `087289eddfe0d2e1efc4eacc564c62fe7f5c7108`；
  [CI #2474](https://github.com/qigao/QuantaPDF/actions/runs/42041388683) 四配置各 127/127。
  本节须以新精确 HEAD 验收，仍为 Draft、未合并或发布。
- Source 的文字 handoff 使用已经保留的真实页面高度，移除整点宽高准入。
  字形 mask 在原 4×4 子像素网格比较完整物理宽高，不再先将页面尺寸截断为整数；
  普通 Scene 编译器取消与此对应的整点页面拒绝。输出按精确设备规划的 ceil 尺寸分配，
  字形、Clip、Fill 与 Image 不拉伸到缓冲区。
- 新公开项覆盖四组非方形页面（11.75×11.25、12.25×12.75、12×11.75、12.25×12 pt），
  八个整数 DPI、真实 Roboto 字形、Text/Fill/RAW Image、多根及 65 叶 Clip、空叶、
  加密／选页／多编码 Contents／detached Bitmap：320 次独立全 RGB、24 次显示旋转。
  额外字形跨越右边和底边；有理数参考还证明“先截断宽高”的错误模型会改变真实像素。
- Source/OOM 项在原文档销毁后验证 24 次完整 RGBA（空白及小数混合页）、不可变 IR、
  逐次 Source C 发布和 C11 malloc 故障，以及实际内存／操作／边／采样／Image／像素 N/N−1。
  历史 128.5×64 pt Hello 拒绝提升为原始独立 glyph golden 加白边的三 DPI 全 RGB、
  重复渲染、thumbnail 和 Bitmap 生命周期。公开／OOM 期限仍为 45/40 秒。
- 本增量沿用 Source 的既有四分之一点页面数值语法；TeXample 千分之一点专用页的文字
  和一般十进制页面仍待实现，不能经 binary32 页面尺寸舍入后冒称精确保留原始视口。
  非零原点／Crop、原始 Rotate、非默认 UserUnit 的文字组合，以及 Image affine、
  通用 Stroke、非整数 DPI 和字体能力继续开放。本地仅静态检查，不运行 Native。

### A2 非零原点与 CropBox 文字 Scene：当前开发增量

- 已验收起点为 #625 的 `e31ae678`，tree `4909002a8994501409e941d9ca42a4de5acd4471`；
  [CI #2475](https://github.com/qigao/QuantaPDF/actions/runs/42050059258) 四配置各 129/129。
  本节须由新精确 HEAD 验收，仍为 Draft、未合并或发布。
- 文字轮廓使用与 Path/Image/Clip 相同的原始可见视口原点；不再要求页面零原点或
  CropBox 与 MediaBox 相同。仅在轮廓投影时减去视口左／下边界，并围绕真实视口高度
  翻转 Y；文字解释器的 CTM 和 q/Q 状态保持原 PDF 坐标，BT 后的路径、图像和 Clip
  回调继续原位冻结，不能重复归一化。
- 七类页面几何包括正负原点、内部 Crop、与 Media 相交／包围 Media 的 Crop、继承的
  MediaBox/CropBox 和零原点 Crop。公开新项在五个整数 DPI 比较 490 次独立全 RGB、
  63 次非方形显示旋转，覆盖真实 Roboto 字形／RAW Image／Fill、多根及 65 叶 Clip、
  空叶、右下边缘字形、加密／错误密码／多编码 Contents／选页和 detached Bitmap。
  有理数参考从原始作者坐标选择采样点与 texel，并证明遗漏字形原点平移会改变像素。
- 新 Source/OOM 使用内部 Crop 和继承负原点 Crop，在原文档销毁后执行 24 次独立
  RGBA、逐次 Source C 发布和 C11 malloc 故障、不可变 IR，以及实际内存／操作／边／
  采样／Image／像素 N/N−1。公开／OOM 期限仍为 45/40 秒，公开 1M 像素预算保留。
- 本增量仍使用既有四分之一点页面格式、原始 Rotate=0 和 UserUnit=1；原始旋转、
  非默认 UserUnit 的文字组合、一般十进制、Image affine、通用 Stroke、非整数 DPI
  与字体能力继续开放。本地仅静态检查，不运行 Native。

### A2 原始 Rotate／UserUnit 文字 Scene：当前开发增量

- 起点为 #625 的 `f2370d4a`，tree `40b9b4c3523442e61ed23b5d8f4833c5053b576e`；
  [CI #2476](https://github.com/qigao/QuantaPDF/actions/runs/42055641385) 的 Linux Release、
  ASan/UBSan 和 Windows LLVM-MinGW 各 131/131，macOS 未分配 runner、排队后取消，
  整轮 failure。该历史结果保留，不能作为本增量的四配置验收。
- 移除文字 handoff 后提前发布 IR 的分支。字形轮廓与 Path/Clip 共用 Source 的
  原始页面 Rotate／UserUnit 变换，RAW Image 仍由同一阶段同步旋转 texel 和 placement；
  完成所有内容解释和页面变换后，仅发布一次普通有序 Scene。CTM、q/Q 和作者坐标
  的解释仍在原始 PDF 空间，不增加新的绘制组合或像素路径。
- 字形二次曲线按最终页面 Y 轴切为单调片段；90°／270° 使用原始 X 极值，避免
  只旋转端点后把非单调曲线交给精确扫描器。原始旋转、UserUnit、Crop 原点归一化
  与请求显示旋转分别保留其语义，页面大小在设备 ceil 前保持精确。
- 新公开两组各 336 次独立全 RGB、72 次显示旋转，覆盖四个原始方向、正负角度
  归一化、六个 UserUnit（0.25/0.75/1.25/1.75/2.75/4）、非零原点和继承 Crop／Rotate、
  原始多根及 65 叶 Clip、空叶、Fill/Image/Text 顺序、加密选页和 detached Bitmap。
  参考使用有理数逆变换，还区分旋转后图像 texel 分界点的采样归属。
- 曲线文字另有 112 次原始二次曲线独立参考的全 RGB、336 次显示旋转，覆盖七个
  UserUnit 和整像素裁切；旧 Rotate90 拒绝提升为 72/96/144 DPI 的独立全 RGB。
  七份新参考直接旋转原始二次曲线，全部通过 60／80 位 Decimal 一致性验证；
  不能用旋转旧 Bitmap 代替具有不同采样相位或恰好命中边界的原始页面旋转。
- 新 Source/OOM 项覆盖 64 次独立 RGBA（32 空白、32 变换混合页）、实际旋转
  Image 的 C++ 分配失败、逐次 Source C 发布与 C11 malloc 故障、文档销毁后 IR／Bitmap
  所有权和实际内存／操作／边／采样／Image／像素 N/N−1，含物理 UserUnit 绘制预算。
  共新增四项 CTest（当前 135 项），期限仍为公开 45／OOM 40 秒。
- 本节仅记录实现和新增验收内容，须以新精确 HEAD 的真实 CI 结果验收；本地只执行
  静态检查和离线独立参考生成，不编译／运行 Native。既有四分之一点页面语法和
  0.25..4 的四分之一 UserUnit 范围保留；一般十进制、Image affine、通用 Stroke、
  非整数 DPI、完整字体与 A2 总项仍开放。PR 保持 Draft，未合并或发布。

### A2 一般小数页面与精确视口：当前开发增量

- 起点为 #625 `375c976b`，tree `040c31fe46840d32de36dbc0763776c3ebfce1de`；
  [CI #2477](https://github.com/qigao/QuantaPDF/actions/runs/42062684380) 四配置各 135/135。
  本节须以新精确 HEAD 的真实 CI 验收，PR 保持 Draft。
- Source 页面盒统一按原始 QPDF 数字的九位小数整数刻度解析，删除四分之一点准入和
  单独 237.133×180.44 页面盒例外；Crop 交集、完整 Media 和物理 UserUnit 预算保持精确。
  原始数字仍限 20 字节、坐标范围 ±1M；非零的第十位小数、非 quarter UserUnit 和
  既有范围外 Unit 继续明确拒绝，未把它们经 double 舍入为已支持值。
- IR 内联持有规范十进制物理 canvas，所有 Source 页都填写；不再把 float 页面元数据
  格式化后当作原始尺寸。设备规划在浮点转换前同时确定 ceil 缓冲区及可见的 4×4
  子像素列／行数，文字、路径、Clip 和图像沿同一个 Scene 采样边界。
- 当前公共 point/rect/affine 改为 double，Source 普通路径／字形／图像、Rotate 和 UserUnit
  不再把小数视口平移缩成 float。字形直线判定扩展式同时保留 coordinate×DPI 和
  随后 coordinate 乘积的残差。当前调用方与测试使用新头文件；不提供旧 ABI 别名或桥接。
- 新小数混合页项有 576 次独立有理数 RGB、144 次显示旋转：六类十进制几何、
  四个原始方向、两个 Unit、文字／路径／图像、多根及空 Clip、继承原点和 Crop、
  加密选页及 detached Bitmap。包含距离整数像素和子像素边界仅 1e−9 点的尺寸。
- 普通 237.133×180.44 原始 PDF 另比较 18 次独立 RGB、9 次显示旋转，覆盖空白页、
  曲线 Hello/Image/Fill 和无文字的三笔绘制；不再仅凭尺寸与三笔数量选择专用曲线内核。
  六份原始二次曲线／矩形独立参考以 60／80 位 Decimal 生成且一致，CI 仅读取参考字节。
- 新 Source/OOM 继续验证 64 次独立 RGBA、全部实际发布／C11 分配故障、旋转 Image
  的 C++ 失败、不可变 IR 和真实 N/N−1。升级旧小数拒绝（包括 ancestry 与 .1/.125
  原点、原始 TeXample 近邻／Crop／Unit／Rotate／Fill），保留真正未实现和精度范围外的失败。
  新增三个现有 CTest（共 138 项），45／40 秒期限和既有工作／像素预算不提高。
- 本地仅静态检查和离线独立参考生成，未运行 Native。Image affine、通用 Stroke、
  非整数 DPI、完整字体与其他 A2/A3 项仍开放；旧 TeXample 曲线内核的专用限制未冒称移除。

### A2 不透明 Image affine：当前开发增量

- 起点为 #625 `e2f217f8`，tree `e18d3cbd1ecb6a58b7cecd308cd039ccd66b267a`；
  [CI #2485](https://github.com/qigao/QuantaPDF/actions/runs/42088165028) 四配置各 138/138。
  本节须以新精确 HEAD 的完整 CI 验收，PR 保持 Draft。
- 普通 Source Image Do 保留有限非奇异 CTM，允许旋转、shear 与镜像；图像 placement
  和 texel frame 作为同一 IR operation 的值传递给有序 Scene。轴对齐 placement 仍直接
  保存原矩形；一般 affine 使用单位矩形与显式映射，沿用一个四边形覆盖与最近邻采样器。
  没有新的 paint-order profile、解析器或 Bitmap fallback。
- C11 在原有物理采样 frame 构建四条图像边；斜边判定与字形共用 FMA expansion，
  不以射线交点的浮点除法决定恰好落在边上的样本。像素中心逆映射决定 texel，4×4
  子像素覆盖再与当前 Clip 图相交。Source 原始 Rotate 同时复合 placement 与 texel
  frame，UserUnit 只缩放世界映射；全 placement 的 AABB 继续计费，Crop 不缩小作者预算。
- 复用现有公开与 Source/OOM 可执行文件，新增四项公开分组及一项 OOM（共 143 项）。
  八类 CTM × 六种顺序、nested/sibling/empty Clip、原点/Crop/继承、原始 Rotate/UserUnit、
  加密和纯 Image／Image+Fill、Gray/RGB，共 672 次独立整数全 RGB、96 次显示旋转。
  两份原 shear 拒绝夹具保留原 PDF，另比较六次完整 RGB 与两次 Source RGBA；
  使用原始 Hello mask 与整数 half-plane，不从渲染器或新 Bitmap 生成 golden。
- 新 OOM 项验证 64 次独立 RGBA、逐次 Source C 发布、真实 affine RAW quarter-turn 的
  C++ 分配失败、C11 malloc 故障、不可变 IR、实际内存/操作/边/采样/Image/像素 N/N−1，
  并在编译后改写原 placement 和映射，验证已编译几何值。45/40 秒期限与资源预算不提高。
- 仍限现有 opaque Gray/RGB 图像语义、整数 DPI、有限坐标包络；奇异矩阵明确拒绝。
  通用 Stroke、非整数 DPI、插值/透明图像、其余图像解码与字体能力继续开放，A2/A4
  总项不勾选。此增量不新增公共 Composer affine 图像 API。
- 本地仅静态检查、独立有理数矩阵组合和既有字形资产核对，未编译或运行 Native。

### A2 普通 Scene 的 binary32 小数 DPI：当前开发增量

- 起点为 #625 `9936b583`，tree `d6bfb0af957547f0eb18ee2a1a20c47227d1cd6b`；
  [CI #2486](https://github.com/qigao/QuantaPDF/actions/runs/42136359944) 四配置各 143/143。
  本节须以新精确 HEAD 的完整 CI 验收，PR 保持 Draft。
- 首轮 `4b997cb9`，tree `0ee75b5ed31f3bdf8ad0c6a29da2f396b9a0e969`，
  [CI #2487](https://github.com/qigao/QuantaPDF/actions/runs/42144605445) 四配置均止于
  sibling Clip 测试的旧 unsigned DPI 回调类型，CTest 未执行；修正测试声明为 float。
  失败记录保留，未重跑或取消作业，生产实现与独立像素参考未再变化。
- 普通 Source Scene 直接保存 API 的实际正有限 binary32 DPI，移除全局整数检查及
  unsigned 转换。字形、Path/Clip、Image、页边界与像素中心使用同一个原始请求值。
  旧显式 Stroke/device 内核继续在自己的入口拒绝不支持的 DPI，不能先截断再选档。
- 规划器保持原有 64 位精确十进制页跨度，用八个 32 位 limb 计算 binary32 乘积和
  像素/子像素整数比较。完整指数范围和原像素预算最多需要 243 位；无分配、无编译器
  大整数扩展、无溢出后重试、无近似 ceil。极小正 DPI 分配真实 1×1 缓冲区，未到
  首个物理样本则保持白色；极大请求由实际像素/资源预算拒绝。
- `0.1f` 的实际值是 13421773/134217728。在 810pt 页上它位于 1.125 像素边界之上：
  2×2 缓冲区、每轴五个可见子像素，不能按十进制 0.1 或整数 DPI 推导。另验证 9/72
  DPI 两侧的相邻 binary32 值、最小 normal/subnormal、非有限/预算失败及后续有效操作。
- 复用既有公开与 Source/OOM 可执行文件，新增四项公开与一项 OOM（共 148 CTest）。
  224 次混合页全 RGB、42 次显示旋转，覆盖九位小数页盒、原点/Crop/继承、Gray/RGB、
  affine Image、真实文字、多根/empty Clip、原始 Rotate/UserUnit 和加密。参考直接使用
  人工给定的精确 DPI 分数，不复用生产规划器或其 limb 算术。
- 六份原始二次曲线参考覆盖小数 DPI 与原始 Rotate/UserUnit：24 次完整 RGB、72 次
  显示旋转。离线 60/80 位 Decimal 一致，三个旧 Hello golden 保持原字节。边界项另有
  12 次完整 RGB；原 0.5/73.5 拒绝提升为八次完整 RGB，C/C++ 所有权旧 73.5 拒绝也
  升级为真正的 9×9 RGBA，保留资源失败的原子输出与 context 生命周期检查。
- 新 Source/OOM 有 64 次独立 RGBA、逐次 Source C 发布、真实 RAW quarter-turn C++
  分配失败、C11 malloc 故障、不可变 IR、N/N−1 和编译后映射改写。45/40 秒期限、
  像素/边/操作/内存/采样预算不变。本地仅静态和离线参考核对，未编译或运行 Native。
- 该阶段未覆盖通用 Stroke、ROI/RGBA、透明及插值图像等。后续进展见下方
  A2 区域渲染、透明页面输出与 A4 图像各节。

### A4 普通 JPEG 图像

- 在 #625 `772b2079` 与 [Native CI #2488](https://github.com/qigao/QuantaPDF/actions/runs/42144942470)
  四配置各 148/148 的基础上，开放 8-bit sequential DCTDecode DeviceGray/DeviceRGB XObject。
  qpdf 读取已打开文档的图像流和无损前置滤镜，现有 libjpeg 解码为 Scene 使用的同一种 RAW 样本。
  页面渲染和独立图像提取共用 DCT 解码。C11 负责仿射 placement、Clip、采样和混合。
- JPEG 头的宽、高和通道数在解码扫描行前核对。PDF 的 APP14、ColorTransform 和三通道缺省转换
  按 ISO 32000-1 表 13 处理，现有 Decode 反转应用于解码后的样本。编解码错误、资源预算和
  分配失败分别传播，整页渲染或提取完成后才交付 Bitmap。
- 两项 CTest 复用公开渲染和 Source/OOM 目标。定值 DCT 块提供独立像素参考，覆盖 84 次完整页面
  RGB、42 次完整提取 RGB、6 种错误、三种滤镜封装、AES-256、仿射/有序混合页、小数 DPI、
  三次 detached Source RGBA、精确源像素预算，以及 libjpeg、样本分配、IR 发布与 C11 OOM。
- 此增量验收的是顺序编码 JPEG。渐进式 JPEG 见下节，CMYK、图像掩罩和插值仍有开放项。

### A4 渐进式 JPEG 图像

- 在 #625 `b99c8d4a` 与 [Native CI #2489](https://github.com/qigao/QuantaPDF/actions/runs/44743010660)
  四配置各 150/150 的基础上，8 位渐进式 Gray/RGB 可经现有 libjpeg 输出到整页 Scene 与独立图像提取。
  Composer 可嵌入同样的 JPEG 数据，导出的 DCTDecode 流保留原始扫描。
- 对多扫描 JPEG，libjpeg 请求的实际系数数组尺寸计入输入与输出样本的字节预算。
  每个新输入扫描按其 MCU 网格和块数收费。所有输入扫描完成后才输出扫描行。
  Source 和提取仍使用原有 64 MiB 数据预算。每次多扫描解码最多计 16,777,216 个块访问。
- 复用两项 JPEG CTest。增量覆盖 36 次渐进式混合页 RGB、18 次提取 RGB、6 种渐进式错误、
  3 次 detached Source RGBA 和系数请求阶段 OOM。17×17 的十扫描 4:2:0 原件通过 Composer
  写出重开，完整 RGB 包含后续 AC 扫描的贡献。独立核对 3,072 个系数字节和 100 次块访问，
  两项预算均验证 N 成功且 N−1 拒绝。

### A4 Composer JPEG 颜色往返

- Composer 在校验 JPEG 时记录实际判定的颜色转换，写出三通道 DCTDecode 流时将
  `/ColorTransform` 写入 `/DecodeParms`。无标记的 RGB 使用 0，YCbCr 使用 1，
  APP14 决定已标记 JPEG 的转换。独立提取和整页渲染都读取同一份 PDF 字典。
- 公开 JPEG 用例对四页实际写出、重开并比较全部 RGB，包含无 APP14 的十扫描 RGB、
  顺序编码 RGB、4:2:0 渐进式 YCbCr 和 Gray。检查显式转换值、压缩字节原样保存和
  重复添加的图像资源身份。沿用现有 150 项 CTest。

### A4 不透明 Image XObject 插值

- 起点为 #625 `c405efaa`、[Native CI #2491](https://github.com/qigao/QuantaPDF/actions/runs/44752347370)
  四配置各 150/150。此增量以新 HEAD 的完整 CI 验收。
- `/Interpolate true` 保存在图像资源，适用于已支持的 8 位不透明 DeviceGray 和
  DeviceRGB，包含 RAW、Flate、顺序与渐进式 JPEG 样本。省略标志或显式 `false`
  使用最近邻，有效类型限布尔值。
- C11 Scene 以设备像素中心逆映射，按四个 texel 中心作双线性插值，边界延伸外圈
  texel。每轴使用 16 位小数权重。图像四边形与当前 Clip 在同一 4×4 网格求覆盖，
  颜色在应用覆盖后才舍入。
  有覆盖的插值像素计四次 texel 访问，无额外采样缓冲分配。
- 公开渲染验证 28 次独立有理数参考的完整 RGB，覆盖仿射、镜像、原始 Rotate、
  Crop、UserUnit、加密页面和小数 DPI，另测错误类型的原子拒绝。现有 C11 设备测试
  验证单列样本、边缘舍入、编译资源快照及预算 N/N−1。共 151 项 CTest。

### A4 RAW／Flate 多位深与共享样本解码

- 起点为 #625 `382e5a6`、[Native CI #2492](https://github.com/qigao/QuantaPDF/actions/runs/44762465606)
  四配置各 151/151。此增量以新 HEAD 的完整 CI 验收。
- 首轮 `1df7c77` 的 [Native CI #2493](https://github.com/qigao/QuantaPDF/actions/runs/44770098029)
  四配置均通过新像素用例，各通过 75 项后止于 Text／Image 的 Source/OOM 预算断言。
  修正文字回调中共享解码错误的传播，保留原预算状态和独立像素参考。
- Source 与独立提取共用样本布局、滤镜解码、predictor 元数据、逐行解包及 Decode。
  不透明 DeviceGray／DeviceRGB 的 RAW／Flate 支持 1、2、4、8、16 位。TIFF 与 PNG
  predictor 通过 qpdf 恢复，行尾填充与原始 16 位大端布局按实际行宽处理。
- C11 对 16 位与非满量程 Decode 使用 16 位工作样本。最近邻和双线性将源色与覆盖
  合成后量化为 8 位。原始 Rotate 以完整 texel 为单位转换；资源记录及预算使用实际字节数。
- 新公开项用原始 PDF 的数学参考比较 42 次整页 RGB、42 次独立提取 RGB 和四类原子错误。
  Source/OOM 验证解包、旋转、IR 发布的分配故障，以及源像素与 C11 字节预算 N/N−1。
  共 153 项 CTest。


### A4 不透明 Indexed 图像

- Source 与独立提取共用 Indexed 调色板解析、样本解包与 Decode。Image XObject
  支持以 DeviceGray 或 DeviceRGB 为基色的 RAW／Flate Indexed 图像，调色板可为字节串
  或流。省略 Decode 时保留原索引；显式 Decode 在线性映射后取最近整数并限制到 hival。
  参见 [PDF 32000-1 §8.6.6.3 与 §8.9.5.2](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/PDF32000_2008.pdf)。
- Source 在采样前将索引展开为紧密的 8 位基色样本。现有 Scene 使用这组样本完成
  Clip、页面旋转、最近邻和双线性采样。展开预算计入原样本、调色板和展开后的像素字节。
- 扩展现有公开图像及 Source/OOM 用例，覆盖两种调色板形式、五种位深、TIFF／PNG
  predictor、Decode、Clip 内的基色插值、旋转后的 RGBA 和实际分配故障。

### A4 不透明 DeviceCMYK 图像

- Source 与独立提取共用四通道 RAW／Flate 样本、TIFF／PNG predictor 及八项
  Decode。对各通道先应用 Decode 并限制到 0–1，再按
  [PDF 32000-1 §10.3.5](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/PDF32000_2008.pdf)
  将 CMY 与黑版转换为 RGB。16 位和非满量程样本以 16 位 RGB 进入现有 Scene。
- DCTDecode 支持顺序和渐进式 CMYK／YCCK。APP14 决定 JPEG 色彩变换，PDF
  ColorTransform 在无 APP14 时生效，Decode 决定各通道是否反转。
- 支持 Indexed 的 DeviceCMYK 调色板，每个条目转换一次。使用 DefaultCMYK 的
  图像需要其声明的色彩空间转换，当前会返回不支持。ICC 色彩管理仍待完成。
- 扩展已有图像测试，比较 CMYK／YCCK JPEG、五种 RAW／Flate 位深、Indexed
  及 16 位插值的整页和提取 RGB。Source/OOM 核对颜色展开、旋转和 IR 发布失败。

### A4 页面设备颜色

普通 Scene 的描边和非描边颜色分别保存当前设备色彩空间与未量化的 RGB 分量。
`G/g`、`RG/rg`、`K/k` 同时选择空间并设置颜色。`CS/cs` 选择 DeviceGray、
DeviceRGB、DeviceCMYK 或指向它们的资源名，并将相应颜色重置为黑色。
`SC/SCN`、`sc/scn` 按当前空间读取 1、3 或 4 个分量。别名最多解析 16 层，
循环引用、缺失资源和不支持的色彩空间都会终止该页。

Source 在首个 `BT` 处传递当前状态和已保存的 `q` 帧。文字对象内外的颜色操作交给
同一个页面解释器，`Q` 同时恢复颜色与分量数。颜色转换沿用图像模块的 DeviceCMYK
公式，输出颜色字节时再量化。路径填充、文字和 stencil 使用非描边颜色，描边使用
独立的笔色和 `/CA`。实际选择带 `/DefaultCMYK` 替换的 CMYK 空间时拒绝渲染。
保留现有 RGB/RGBA 输出与合成管线，ICC、Pattern、专色和软蒙版组内的 CMYK 填充待实现。

`quantapdf.native_stroke_color` 比较跨文字对象、图形状态栈和裁剪的整页 RGB，
并独立检查填充与描边的 RGBA 分量。`quantapdf.native_graphics_state` 使用黑色字形的
覆盖率检查青色字形，并核对结构化文本快照的 ARGB。`quantapdf.native_image_depth`
检查 stencil 颜色和默认空间覆盖。

### A4 图像颜色键遮罩

- Image XObject 的颜色键 `/Mask` 数组由 Source 与独立提取共用解析器。
  每个原始样本在 Decode 和调色板查找前与闭区间比较，所有分量同时命中时透明。
  参见 [PDF 32000-1 §8.9.6.4](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/PDF32000_2008.pdf)。
- Source 在现有图像资源中发布 alpha 平面。颜色与 alpha 一起旋转，沿用同一个
  Scene 中的仿射和裁剪。双线性采样先按 alpha 加权，然后将可见颜色与背景合成。
- 验收覆盖 8／16 位 RGB、反向 Decode 的 Indexed 图像、Clip、旋转、三类非法范围，
  以及 alpha 展开、旋转、IR 发布和保留字节预算。

### A4 显式位图遮罩

- `/Mask` 引用的 ImageMask 保留独立的 1 位样本布局和两个允许的 Decode 方向。
  可省略 BitsPerComponent，显式指定时为 1。底图和遮罩在同一单位方形内各自采样，
  支持不同分辨率和各自的 Interpolate。
  参见 [PDF 32000-1 §8.9.6.2–3](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/PDF32000_2008.pdf)。
- Source 的 alpha 平面随底图同向旋转。C11 Scene 使用遮罩自己的分辨率并计入源像素、
  采样和保留字节预算。提取在原图像素中心采样遮罩，写回 IR 时保留独立的 1 位遮罩流。
- 测试验证原始和逆向 Decode、RAW／Flate、不同尺寸、旋转、Clip、双线性、重开结果、
  不合法的遮罩声明、分配失败和预算。

### A4 独立 stencil 绘制

- `Do` 直接绘制 `/ImageMask true` 的 Image XObject 时，使用当前非描边 DeviceGray／DeviceRGB／DeviceCMYK
  颜色。默认 Decode 的 0 位绘制颜色，1 位保留背景，`[1 0]` 反转。参见
  [PDF 32000-1 §8.9.6.2](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/PDF32000_2008.pdf)。
- Source 将一个纯色像素和独立的 1 位遮罩采样网格放入现有的 Image Scene，沿用仿射、
  Clip、Rotate 和 Interpolate。绘制时读取 `q/Q` 及文本前后的当前图形状态。源像素预算
  计入生成的纯色像素及每个遮罩样本。
- 覆盖默认黑色、同一 XObject 多色绘制、裁剪恢复、Flate 反向 Decode、旋转、遮罩插值、分配失败和源像素预算。
- 提取按每次出现时的非描边颜色和透明度生成位图，保留源遮罩的单分量、1 位信息。
  同一遮罩可随 `q/Q`、Form 和局部颜色资源生成不同结果。图案色和替换设备色空间
  仍不支持。普通图像的样本不依赖当前填色。

### A4 内联图像

- 页面和普通 Form 的 `BI … ID … EI` 由 qpdf 在原内容流中分词。按
  [PDF 32000-1 §8.9.7 表 93、94](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=223)
  展开字典、颜色空间和过滤器缩写。直接设备色名称优先于同名资源。
  支持设备色、以设备色为基色的 Indexed 字符串调色板、当前资源中的受支持颜色空间和 stencil。
- 原始样本按每行位数向上取整，保留末尾的空白像素。每次绘制只为当前图像建立临时流，
  复用现有图像解码、像素预算和 C11 绘制。文字提取只检查内联对象的语法。
  `JPXDecode`、`JBIG2Decode`、`Crypt` 和未支持的过滤器不会产生部分图像列表。
- `native_inline_images` 和 `native_inline_images_oom` 验证逐像素绘制、脱离文档的提取结果、
  混排、局部资源、过滤器链、错误退出、重复 Form 的累计预算和分配失败。

### A4 Image XObject 灰度软遮罩

- 直接的 DeviceGray `/SMask` 图像与底图各自采样、映射到同一单位方形。`/SMask` 优先于同一
  XObject 上的颜色键和显式 `/Mask`。参见
  [PDF 32000-1 §11.6.4.3、§11.6.5.3](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/PDF32000_2008.pdf)。
- 整页渲染和图像提取共用软遮罩解码与采样，应用 Decode，并保留 16 位样本和插值精度。
  Scene 将其与底图色样及已绘制的背景合成。写回 PDF 时保留软遮罩的分辨率、精度与 Interpolate。
- 覆盖 RAW／Flate、不同分辨率、16 位插值舍入、裁剪、旋转、全透明和半透明、预算、分配失败及写出重开。
  JPEG2000 内嵌 alpha 待实现。

### A4 预混合图像的 Matte

- DeviceGray／DeviceRGB／DeviceCMYK 图像使用 `/Matte` 时，底图与软遮罩必须同尺寸。
  页面渲染和提取共用解析与颜色还原，先应用 Decode，再逆转预混合。CMYK 在原色彩空间还原后转为 RGB。
  零透明度样本没有可还原颜色，规范化为零色值。参见
  [PDF 32000-1 §11.6.5.3](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/PDF32000_2008.pdf)。
- Scene 保留 16 位还原色样，继续按图像与遮罩各自的 Interpolate 采样。写回 PDF 时
  输出已还原图像和普通 `/SMask`，重开无需再次还原颜色。
- 验收覆盖零透明度、CMYK 转换顺序、RGB 双线性、旋转、非法色值和尺寸、源像素预算、
  分配失败和写出重开。

- Indexed 的 `/Matte` 通过单个有效索引取得调色板中的底色。Source 先按图像 Decode 选取
  预混合色，再按该像素的 alpha 在调色板基色空间还原，之后转换 CMYK 和执行插值。
  同一索引可因 alpha 不同还原出不同颜色。支持 DeviceGray／DeviceRGB／DeviceCMYK
  基色，以及字节串或流形式的调色板。

### A2 普通页面的边存储

12 点 Roboto 的 `Hello` 使用半点画笔、每个字母间隔一个 em 的起点时，
`quantapdf.native_text_modes_oom` 的执行记录显示，72、96、144 DPI 分别需要
900、1024、1156 条边，对应 819712、1628160、3750080 次采样检查。
过去公共入口的 512 条边会在整词完成前拒绝绘制。

普通页面从 512 条边起步，容量不足时按倍数增长，末次扩容受调用方预算约束。
公共入口使用现有 C11 内核的 65536 条边上限，私有调用可指定更低的值。
直接按上限预分配会增加小页面的常驻内存。分段绘制还需重新处理跨段的非零绕数和裁剪。
当前实现保留一个连续数组，绘制和裁剪通过下标访问，扩容时同时计入新旧两块存储。
新分配失败时旧数组仍归编译器，统一清理且不发布部分结果。800 万采样检查上限不变。

这次调整不改变公共 ABI 或文件格式。`quantapdf.native_signed_re` 验证 65536 条边和
超限的不同结果，文字测试还覆盖扩容分配失败、精确边数和少一条边的预算。
回退时恢复公共入口的 512 条边预算即可复现旧边界，长描边和大路径将重新被拒绝。

### A3 简单字体的 Differences 和字形名

- `Differences` 保留原码到字形名的映射，允许乱序的连续区间，拒绝重叠和越界。
  原码决定 PDF 字宽和词间距。Core 14 缺少显式字宽时使用重映射后的 WinAnsi
  字宽。提取优先使用 `ToUnicode`，其余支持拉丁字形名、标准 Macintosh 名字、
  `uniXXXX`、`uXXXX` 及下划线连接的序列。多个标量共用一个原码的选区。
  参见 [PDF 32000-1 §9.6.6](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=272)
  和 [Adobe 字形命名规则](https://github.com/adobe-type-tools/agl-specification)。
- 非符号 WinAnsi TrueType 优先按单个 Unicode 标量查询 (3, 1) 字符表。
  只有缺少映射时才按完整名称查
  [post 1.0 或 2.0](https://learn.microsoft.com/en-us/typography/opentype/spec/post)。
  [标准名称顺序](https://developer.apple.com/fonts/TrueType-Reference-Manual/RM06/Chap6post.html)
  与 WinAnsi 共用字符数据。自定义名称只在解析期间借用字体字节，结果写入原有的
  256 项字形索引。字符表损坏时直接失败，禁止借另一个表掩盖错误。
- `native_glyph_names` 检查原码宽度、像素、名称冲突时的选择顺序、复合字符搜索框、
  截断的名称表和非法区间。`native_cjk_oom` 在名称映射和临时视图分配时注入失败。
  若需回退名称查找，保留字符表校验，对未解析的选中名称返回不支持。

### A3 内嵌符号 TrueType

- 简单 TrueType 字体的描述符设置 Symbolic 时忽略 PDF 的 `Encoding` 和
  `Differences`。未声明 `Encoding` 时也走字节映射。PDF 字宽始终按源字节查找。
  字体程序存在 Microsoft Symbol (3, 0) 子表时，统一选取 `00`、`F0`、`F1` 或
  `F2` 高字节。只有缺少该子表时才按原码查询 Macintosh (1, 0)。
  参见 [PDF 32000-1 §9.6.6.4](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=275)。
- 支持 [OpenType cmap 格式 0、4、6](https://learn.microsoft.com/en-us/typography/opentype/spec/cmap)。
  字体程序解析时验证子表范围、分段顺序、偏移和最多 256 个字形编号。
  保留原表的借用视图，沿用单字节字形索引和轮廓缓存。子表损坏、码段不支持或
  字形缺失时终止绘制。缺少 `ToUnicode` 时仍能绘制，提取和搜索不猜测 Unicode。
- `native_symbol_ttf` 用同一组轮廓验证两张表冲突时的选择顺序、原码首尾字节、
  损坏的首选表、字宽与词间距、页面和 Form 的 72、144 DPI 像素、文字提取和搜索框。

### A3 内嵌 WinAnsi TrueType 与字形复用

- 页面和普通 Form 支持标记为非符号的简单 TrueType 字体，要求内嵌 `FontFile2`。
  单字节原码索引 PDF 字宽，WinAnsi 字符通过字体的 (3, 1) 格式 4 `cmap` 选择字形。
  `ToUnicode` 只参与提取。暂不支持 WinAnsi 到 Macintosh 的转换。参见
  [PDF 32000-1 §9.6.6.4](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=274)。
- 参考 gCanvas 的 `Font::load_from_memory` 和 `Font::ensure_glyph`，字体持有稳定的字节，
  按需解码。导入 PDF 时多个编码或 CID 可以共用一个字形，绘制仍要逐次应用字宽、
  变换、笔刷与 Clip。因此以字体资源和 GID 复用设计空间轮廓，由现有 C11 管线生成像素。
  无需字体发现、GPU 图集或系统字体依赖。
- 首次请求轮廓时校验整个 `loca`，包含末尾偏移。之后通过借用视图以 O(1) 时间
  定位 `glyf`，子集写出沿用同一校验。每个字体保留 G 个字形时，查询为 O(log G)。
  单次页面投影内所有字体共用 8,192 个轮廓点的缓存额度，空字形计一点。
  放不下的新轮廓仅供本次使用。每次绘制仍计入页面的 4 MiB 字形命令预算。
  投影结束时释放缓存，IR 持有独立命令。内存分配失败直接返回 NOMEM。
- `native_winansi_ttf` 对照 Roboto 的三个 DPI 像素基准，验证复合字形、表单、
  字宽、搜索框以及损坏字体的错误输出。`native_cjk_oom` 验证 96 次绘制的解码次数、
  缓存满时的临时轮廓、逐次命令计数和分配失败。若需回退缓存，可移除字体内的
  轮廓表并直接使用本次解码结果，保留字符映射、偏移表校验和绘制顺序。

### A3 横排内嵌 CMap 和中文字形

- Type 0 的 `Encoding` 支持 `Identity-H` 和内嵌横排 CMap。按字节逐位匹配
  1 至 4 字节码空间，拒绝相交、前缀歧义、越界和截断。原始编码保留前导零。
  `cidchar`、`cidrange` 得到 CID，再读 `DW/W` 和 `CIDToGIDMap`。
  缺字时优先按 `notdefchar`、`notdefrange` 选择字形。未指定时可按下节规则
  补齐有明确字符映射的缺字，其余未定义编码沿用原字体的 CID 0。
  参见 [PDF 32000-1 §9.7.6](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=288)。
- 绘制独立于 `ToUnicode`。提取时优先按原始编码查询该表，缺少整张表时仅支持
  下节的四个 Adobe 字符集映射。一个字形只前进一次。只有单字节 `<20>` 应用
  `Tw`。选区和搜索保留对应字宽。
- `Encoding` 和 `ToUnicode` 分别沿流字典的 `/UseCMap` 引用同类父表。
  码空间由根表定义，子表可分别覆盖 CID、缺字和 Unicode 映射。编码表可以
  使用具名的 `/Identity-H` 作为根，按需计算 CID。流内的 `/Name usecmap`
  必须在映射段之前且与字典指向的父表同名。参见
  [PDF 32000-1 §9.7.5.4](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=286)
  和 [Adobe 5014 示例 14](https://adobe-type-tools.github.io/font-tech-notes/pdfs/5014.CIDFont_Spec.pdf#page=56)。
  每条链含根最多五层，合计最多展开 65,536 项，被覆盖的条目也计入。
- `native_cjk` 在页面和普通 Form 中混排拉丁字母和汉字，核对 72、144 DPI 的像素、
  UTF-8、搜索框及错误输出。`native_usecmap` 核对继承、局部覆盖、循环和上限。
  `native_cjk_oom` 检查父子表分配与 IR 发布失败。
  测试字体 QuantaGrid 由 `tools/qualification/native_cjk_font.py` 生成，轮廓为本项目绘制。

### A3 预定义中日韩横排编码与 Windows 字体选择

- [PDF 32000-1 表 118](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=281)
  的横排编码中，简中 7 种、繁中 7 种、日文 11 种、韩文 6 种可直接用于
  `Encoding` 或作为其 `/UseCMap` 根表。字体的 `CIDSystemInfo` 必须与该表的
  Adobe-GB1、CNS1、Japan1 或 Korea1 集合匹配。各表保留自己的码空间、
  控制码缺字规则、拉丁字母与空格映射。具体名称见 [SDK 手册](native-sdk.md#horizontal-cmaps)。
- 按 [§9.10.2](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=301)，
  四个集合缺少 `ToUnicode` 时按原始 CID 查 Unicode。单码位直接索引，变体序列或
  多字符映射按偏移取完整序列。显式 `ToUnicode` 中的空洞保持 U+FFFD，损坏的映射
  直接报错。具名父表支持四个集合各自的 UCS2 表。
- 系统字符集转换无法提供 PDF 专用 CID 与缺字映射。使用
  [Adobe 官方数据](../THIRD_PARTY.md#adobe-cjk-cmaps)生成只读数值表，
  避免运行时查找文件，也避免在每个字体对象中展开相同的父表。单、双字节编码
  共享 64 项数据块，四字节编码在有序区间中二分查找。每条链仍计入预定义根表的层数。
  Unicode 采用 Adobe-GB1-UCS2 9.000，增补集 6 的 288 个 CID 取官方
  `cid2code.txt` 的 UTF-32 值，并逐项核对 GBK2K-H 和 UniGB-UTF16-H。
- `native_gb1` 核对页面和 Form 的像素、字宽、提取、搜索及错误输出。
  构建无需下载资源。维护时可在新目录运行
  `python tools/qualification/native_cjk_cmaps.py build/cjk-input --download --check`
  验证来源及生成结果。保留已下载的目录再验证时省略 `--download`。
  `native_cjk_collections` 逐一核对新增 24 个编码，并覆盖集合不符、截断和多码位。

缺少内嵌字体时，系统排版会改变 PDF 原有字宽和字距。沿用 gCanvas 的系统字体
查找思路，将 Windows 适配限制在字体选择与读取。选择范围仅限以上集合的横排
CID 字体，允许未嵌入程序且没有显式 GID 流的字体，以及显式 GID 流缺少条目或
条目为零且没有显式缺字规则的字形。有效内嵌轮廓始终优先。损坏的字体程序、
不支持的格式或读取错误终止请求。每个替代字形需要一个明确的 Unicode 码位，
保留 PDF 字宽与变换。系统字体没有匹配的字形时返回 UNSUPPORTED。

先核对请求的字体族，包括字体名称表中的本地化别名。缺少字体或字形时按集合选择
[区域字体](native-sdk.md#installed-cjk-fonts-on-windows)。不将 PDF 内名称作为文件路径。
GDI 仅读取所选静态 TrueType 字体的五张表，TTC 的其他成员不进入解析器。
每次页面投影独占表存储和借用这些表的字体，最多 32 个字体族与字重组合，累计
64 MiB 表数据。字形缓存键包含实际字体来源和 GID。轮廓缓存仍限 8192 个点，
每次投影生成的字形命令按有效载荷累计 4 MiB，生成独立 IR 时另有一次复制。
通过 `native_installed_cjk` 的进程私有测试字体验证解析、缺字、错误和像素，
`native_cjk_oom` 覆盖新预算两侧。公开接口不变，其他平台仍需内嵌字体。
不同机器的字体版本会影响图形，需要稳定输出时嵌入使用的全部字形。回退时可保留
多语言 CMap 数据并撤回 Windows 字体选择分支。尚未支持纵排和 CFF 轮廓。

### A3 嵌入 TrueType 填充文字的仿射变换

页面及普通 Form 中的 WinAnsi、符号 TrueType 和内嵌横排 `CIDFontType2` 文字支持旋转、
斜切和反射。行矩阵和行内水平位移共同表示当前文字位置。字宽、字符间距和
`TJ` 调整在文字空间累积，`Tm`、换行和新文字对象重置位移。负字号或负水平
缩放会改变基线方向，提取时的空格推断和搜索框使用同一方向。

Source 先把端点和控制点映射到页内坐标，再按扫描方向切分二次曲线并升为三次。
原始 `/Rotate` 为 90° 或 270° 时按页内 X 极值切分。这样斜切后的曲线仍满足
C11 扫描器的单调性要求，显示旋转仍在采样之后执行。绘制轮廓时遇到零水平缩放、
奇异矩阵、轮廓坐标或命令超限时不发布位图。零字号保留字符间距，不绘制或收集轮廓。
结构化提取仍要求非零大小的字格。

`quantapdf.native_public_ttf` 和 `quantapdf.native_affine_text` 使用
[独立二次曲线参考图](../tests/native/goldens/README.md#embedded-truetype-text-m0)
核对普通页、Form、负缩放、原始页面旋转及透明区域。另测反向排版的空格、
搜索位置和已有绘制之后失败的整页行为。

### A3 文字描边、隐形文字和字形裁剪

文字渲染模式属于图形状态。对于上节的横排嵌入字体，`3 Tr` 保留字距和提取结果，
不增加绘制操作。`0 Tr` 填充，`1 Tr` 描边，`2 Tr` 逐字形先填充再描边。
`4 Tr` 到 `7 Tr` 分别沿用前四种绘制方式，并按文字对象收集原始字形轮廓，
在 `ET` 将全部子路径按非零绕数规则一次求值，再与当前裁剪求交。
参见 [PDF Association 操作符说明](https://pdfa.org/download-area/cheat-sheets/OperatorsAndOperands.pdf#page=1)。
在对象内从裁剪模式切回非裁剪模式属于格式错误。纵排仍待实现。

按 [PDF 1.7 §9.3.6](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=254)，
一次显示多个字形时，后一个字形的填充可覆盖前一个字形的描边。Source 逐字形提交绘制，
每次描边复用路径的画笔、变换和设备预算。文字矩阵只改变轮廓，线宽和虚线由图形 CTM 变换。
这避免了整行先填充再描边造成的遮挡错误，也不需要独立的字形描边器。
默认文字挖空模式支持多字形透明描边，同一文字对象内可以切换颜色、透明度和混合模式。
显式 `/TK false` 时各字形按顺序合成。单个字形内部的填充与描边仍按挖空规则合成。
回退描边时需一起恢复 Source 的模式限制和相应测试预期，既有路径描边仍可独立工作。

逐字形求交会丢失分离的字母，逐字形取并集则无法抵消相反绕向的轮廓。
因此 Source 在现有裁剪图中为每条完整文字路径保留独立叶节点，沿用页面的旋转、
UserUnit 和生命周期。C11 使用字形扫描器在 4×4 子采样格上求值，保留曲线精度。
同一裁剪根的连续绘制可以共用交集。一次渲染至多需要两张区域大小的 16 位覆盖图，
一张保存当前交集，另一张供下一次求交或普通字形绘制复用。两张图均计入页面内存预算。
此变更仅涉及私有 IR。回退时需一起移除新增模式的解析、叶节点和采样处理。

`quantapdf.native_text_modes` 核对重叠字形的填充与描边、画笔变换、跨多个文字显示操作的路径、重复裁剪、反向轮廓抵消、
图像与文字受裁、透明区域、Form、搜索和错误原子性。
`quantapdf.native_text_modes_oom` 覆盖 IR 发布、设备分配失败、内存和采样预算边界。

### A5 普通 Form XObject

普通 Form 在每次 `Do` 时展开到当前页的有序场景。第一个 Form、`Tr` 或 `BT` 将当前状态和
已保存的状态栈一起交给图文解释器。每个 Form 复制调用点状态，使用独立的操作数、
文字矩阵和空的 `q/Q` 栈，返回后由父解释器继续。调用点、返回点和文字对象入口
都必须位于完整路径之间。Form 与已有软遮罩共用矩阵和边界解析，四角经 CTM 变换后
生成真实裁剪轮廓，与调用点的 Clip 求交。普通 Form 直接按序合成，无需额外位图。
带 `/Group` 的 Form 需要独立的组混合语义，当前仅支持下节的专用软遮罩组。

局部资源字典独立解析图像、字体、颜色及图形状态，显式空字典不能跨层查找。
旧文件省略字典时，渲染、文字与图像提取均使用当前页的有效资源。
参见 [ISO 32000-2 §7.8.3 勘误](https://pdf-issues.pdfa.org/32000-2-2020/clause07.html)
及 [§8.10.2](https://pdf-issues.pdfa.org/32000-2-2020/clause08.html)。
同名字体按 qpdf 对象身份区分。每页最多 256 个字体对象，已解码 Encoding、ToUnicode、
TrueType 字体程序、CID 和单字节字形映射共用 8 MiB 存储预算。字形轮廓沿用 A3 的仿射变换。

仅检查活动调用链中的循环，允许同一对象重复绘制。Form 深度最多 32 层，
每次调用的解码长度计入页面内容预算，普通 Form 另有每页合计 8 MiB 限制。
绘制、字形和图像资源沿用同一页的预算，执行失败时整页不发布。回退该增量时
须同步还原 `Do` 分派、资源作用域和固定语料的空 Form 预期，保留原 PDF 与校验值。

`quantapdf.native_form_xobjects` 覆盖重用、嵌套、同名资源、斜切、反射、画笔与字体、
透明度和遮罩，比较手算像素及等效展开页的整页和旋转区域。
`quantapdf.native_form_xobjects_oom` 检查内容字节、绘制数量、分配失败与 IR 生命周期。

### A5 图形状态的软遮罩组

- `gs` 支持由矢量填充（或空组）生成的 `/SMask /S /Alpha`。Source 使用调用点
  CTM 与 Form Matrix 冻结遮罩。每笔填充先与组内 Clip 和 Form BBox 求交，再按各自的
  `/ca` 合成同一子像素的不透明度。普通组按 source-over 累积，`/K true` 组取最上层
  覆盖形状的不透明度，包括零。参见
  [PDF 32000-1 §11.4.6、§11.5.2、§11.6.5.2](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/PDF32000_2008.pdf)。
- Fill、Image 和文字轮廓在当前页面 Clip 内应用遮罩。新的遮罩取代旧的，`/None` 清除，
  `q/Q` 恢复当前遮罩及组内填充不透明度。图像自带的 `/Mask` 或 `/SMask` 优先。
  页与遮罩内容共享解码字节预算。
- `/S /Luminosity` 支持 DeviceGray／DeviceRGB 矢量填充与可选的 `/BC` 背景色。
  遮罩组在子像素采样时将各笔亮度按 `/ca` 合成到背景上，使用 Normal 混合，支持
  knockout。Form BBox 外及未绘制的区域使用背景亮度，包括空组。写出使用等效的
  DeviceGray 遮罩，保留每笔亮度、透明度及背景亮度。参见
  [PDF 32000-1 §11.5.3、§11.6.5.2](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/PDF32000_2008.pdf)。
- 两种软遮罩均支持一输入一输出的 Type 0 采样、Type 2 指数插值、Type 3 拼接与
  Type 4 计算 `/TR`。
  Type 0 支持 1／2／4／8／12／16／24／32 位样本、线性与三次插值及 `/Encode`／`/Decode`。
  小于四点的表按规范使用线性插值。
  Type 3 可组合和嵌套已有函数，按 `/Bounds` 选取子函数并按 `/Encode` 映射输入。
  Type 4 支持表 42 操作符，保留原始程序用于写回，执行时计入子像素工作预算。
  每程序限 64 KiB、4096 条指令与 100 项操作数。每页采样表、程序及指令合计限 1 MiB。
  每个子像素先合成组遮罩，再计算函数。各层应用自己的 `/Domain` 和可选 `/Range`，
  最终遮罩限于 [0,1]。空组和 Form BBox 外同样应用函数。写出保留函数树和参数。参见
  [PDF 32000-1 §7.10.2–5、§11.6.5.2](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/PDF32000_2008.pdf)。
- 覆盖部分透明重叠、knockout、各笔 Clip、超过 64 个填充、Form Matrix、文字、图像、
  PDF 写回重开和 IR 发布失败。

### A5 页面绘制的透明度与挖空

- Normal 混合的路径填充、图像和文字轮廓支持 ExtGState `/ca`。Source 为每笔绘制保存
  当前透明度与 Clip／软遮罩，`q/Q` 跨越 `BT/ET` 时也恢复透明度。采样先应用 Clip
  和生效的遮罩，再乘以 `/ca` 并按绘制顺序执行 source-over。
- 路径和文字描边使用 `/CA`。按 [PDF 1.7 §9.3.8](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=256)，
  默认文字挖空对整段 `BT/ET` 生效。相邻同状态填充可合并覆盖率。状态发生变化或有描边时，
  仅合并覆盖率会丢失每个采样点的颜色和透明度，而顺序叠加会让重叠区变深。
- Source 在私有 IR 中用首笔记录连续挖空组的长度。默认文字对象的透明绘制共用一组。
  按 [PDF 1.7 §11.7.4.4](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=365)，
  `/TK false` 下同一字形的填充与描边仍构成一组。`B`、`B*`、`b`、`b*` 也使用这条规则。
  普通不透明绘制保留原来的绘制顺序和抗锯齿处理。
- C11 在展开字形后按组逆序检查各笔的 4×4 采样点。每个点取最上层形状，
  以组开始前的背景计算混合色和不透明度，组结束时统一写回。硬裁剪改变形状，
  软遮罩只改变不透明度。即使遮罩只含单个不透明填充，也保留遮罩节点。
- 一个渲染区域共用一张临时像素表，保存已覆盖点、预乘颜色、透明度及需要结算的像素链。
  内存按区域像素数计入页面峰值预算，只有实际挖空组才分配。分配或采样失败不发布位图。
  公共 ABI 和 PDF 文件格式保持不变。回退需同步恢复 Source 的多状态拒绝条件和私有 IR 解析。
- `native_text_modes` 和 `native_graphics_state` 覆盖重叠、透明背景、零透明度、混合模式、
  软遮罩和裁剪。相应 OOM 测试覆盖分配失败、内存和采样边界。其他 Luminosity 色彩空间
  及遮罩组内图像、文字和嵌套组仍待实现。

### A5 路径填充、图像与文字的混合模式

- RGB 页面路径填充支持 ExtGState `/BM` 的 Multiply、Screen、Overlay、Darken 和 Lighten。
  `f` 与 `f*` 按顺序使用当前混合模式、`/ca`、Clip 和软遮罩。混合使用 4×4 采样的像素覆盖率
  和 8 位中间颜色与 alpha。含这些模式的页面先在透明背景上合成，最后应用显示白底。
  [PDF 32000-1 §11.3.5、§11.4.7](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/PDF32000_2008.pdf)
- 写回保留 `/BM` 和绘制顺序。Source 的显示白底留在页面组外，Composer 指定的背景仍作为实际图形写出。
  验证包括透明、半透明及不透明背景，72／144 DPI 的裁剪和软遮罩，以及写回重开后的像素。
- 页面图像复用这五种混合模式。最近邻与双线性采样保留源通道精度至混合阶段。
  支持图形状态 `/ca`、Clip 和软遮罩。图像自带的 `/Mask` 或 `/SMask` 优先于
  图形状态软遮罩。验证覆盖 16 位图像、插值软遮罩、色键和写回重开。
  [PDF 32000-1 §11.6.4.2](https://opensource.adobe.com/dc-acrobat-sdk-docs/standards/pdfstandards/pdf/PDF32000_2008.pdf)
- 填充模式的文字轮廓复用这五种混合模式。同一个 `BT/ET` 内使用相同颜色、混合模式、
  `/ca`、Clip 和软遮罩的重叠字形按默认 text knockout 合并。验证覆盖 72／144 DPI、
  软遮罩与裁剪、`q/Q` 恢复、Composer Multiply 文字写出后重开。
  [PDF 32000-1 §11.6.7](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/PDF32000_2008.pdf)
- Source 原生渲染支持 ExtGState 的布尔 `/TK`。在 `BT` 固定该对象的 knockout 状态，
  `q/Q` 保存和恢复它。使用 `/TK false` 时按顺序合成每个字形的覆盖率，允许同一对象
  内切换颜色、混合模式及透明度。对象内部设置 `/TK` 或使用非布尔值返回格式错误。
- Composer 图形状态支持继承、启用和禁用 text knockout。写出时继承省略 `/TK`，
  启用和禁用分别写为 `true` 和 `false`，图形状态在 `BT` 前应用。
  72／96／144 DPI 回归重开 PDF，比较同一 glyph run 中半透明重叠字形的像素。
- 遮罩组内的非 Normal 混合、其余模式和 `/BM` 数组仍待实现。

### A2 透明页面输出

公开 `quantapdf_render_page_with_options` 使用现有 `alpha` 字段选择背景和通道。
默认值 0 保留白底 RGB，1 在透明黑上绘制，返回逐行紧排的非预乘 RGBA8。
页面显式画出的不透明白色仍然可见。空白处四通道均为零。
请求只改变本次编译的顶层画布，不修改 Source IR、资源、Clip 或透明图层。
Normal 及其他混合模式都保留最终 alpha，只有 RGB 请求需要把混合结果铺到白底。
从白底 RGB 反推覆盖率无法区分白色绘制和空白，也会丢失半透明像素的原色。

同步调用沿用当前页面的像素、工作量及内存上限。内核结清页面账本后交出独占的
RGBA 缓冲区，RGB 沿用三通道转换，RGBA 直接转交 Bitmap。请求的整直角旋转
在采样后按完整像素重排，分配成功并填完新缓冲区才释放旧缓冲区。出错时释放
本次临时资源并保留空输出。成功位图独立持有 Context，释放位图时释放像素。
无新增线程、缓存或公共结构字段。缩略图仍走白底 RGB。按需将调用方的
`alpha` 设回 0 即可使用原输出。

### A2 区域渲染

普通有序 Scene 的 `clip_enabled` 选取显示页面上的矩形。原点在应用 CropBox、
UserUnit 和原始 Rotate 后的左上角，单位为点，向右和向下为正。区域在请求的
显示旋转前选取。左上像素坐标取 `floor(point * dpi / 72)`，右下开区间端点
取 `ceil(point * dpi / 72)`。两个 binary32 输入先扩展到 double 再相乘。
该规则包含与矩形相交的完整像素，保留原采样位置。子像素裁切继续由 PDF 的
Clip 和精确物理页边界处理。超出页面的像素保留白色或透明黑。

规划器分别记录完整页面的采样范围和本次输出范围。页面和区域每轴坐标限于
现有设备范围，输出像素上限作用于区域面积。仅为区域分配像素和字形掩码，
在全局坐标中求路径、Clip、文字和图像覆盖，再用局部下标写入。整页裁后复制
仍需分配整页且会拒绝高 DPI 下的小块请求，移动每个绘制对象则会改变边缘取样。
仍完整解析来源并校验资源，保留 Source 页面和图像预算，不跳过区域外的解析错误。
独立几何内核暂不支持区域，返回 UNSUPPORTED 和空输出。关闭
`clip_enabled` 可恢复整页渲染。

### A2 整页渲染的尺寸与工作量

620×760 点的中文样张在 144 DPI 下需要 1240×1520 像素，原有的 100 万像素限制
会拒绝整页。即使降低 DPI，大面积路径的每个采样点遍历全部边也可能耗尽预算。
在公开入口自动拆成多次区域请求会重复解析页面，还会给每块重置工作预算。
普通 Scene 继续一次解析并生成一张位图，在 C11 内核中按扫描行复用交点。

- 按设备规划后的实际输出面积限制整页或区域，最多 4,194,304 像素。单张紧排
  RGBA8 位图最多 16 MiB，另计几何、掩码、合成及旋转所需空间。完整页面和区域
  各轴仍限 1,000,000 像素。源页面、图像、TeXample 和三分支内核保留原有限制。
- 一个请求的光栅工作上限为 `max(8,000,000, 64 × 输出宽 × 输出高)`。每像素 64
  对应四次完整的 4×4 覆盖判断，边、裁剪等额外工作也要计入。私有调用方指定的
  更小上限仍生效。任何一步超限都返回 UNSUPPORTED，释放临时内存且不发布位图。
- 宽度至少 16 像素、无需掩码或裁剪的普通填充按最多 512 像素分块。每条子扫描线
  按原始采样位置二分查找交点排除的首列，累积绕数变化，分别按非零或奇偶规则判定。
  每块计入访边、二分比较和采样判断。文字按原始控制点外包框向外扩一像素，
  与可见范围相交，只清除并合成这部分字形掩码。
- 带路径裁剪或矢量软蒙版的宽填充也复用扫描线交点。每块最多 128 像素，
  以固定大小的子行数组保留各采样点的覆盖状态，先对路径和裁剪求交，再按原顺序
  合成蒙版分支、执行转换函数，最后汇总到像素。若没有交点分开块内的采样点，
  只需一次绕数判断即可确定整段裁剪结果。提前把各层折算为覆盖比例会丢失
  相交位置，逐样本遍历全部边又会重复耗费工作预算。每个分支和采样仍计入同一请求，
  分块不重置上限。文字裁剪、挖空绘制组和细线距离判断保留逐点算法。所有路径
  都以完整页面为采样原点。

公开 API 和位图所有权不变。应用可继续指定小区域控制峰值内存。回退时恢复原来的
输出、采样上限与逐点填充，超过旧上限的整页将重新需要调用方分区。
`quantapdf.native_large_page` 逐像素核对 RGB 和 RGBA 的斜边、奇偶孔洞与中文，
以窄区域对照跨块采样，并检查多次重绘耗尽预算后的空输出和下一次区域渲染。
`quantapdf.native_graphics_state` 对比跨块整页和窄条逐点采样的 RGB、RGBA，
覆盖曲线、奇偶孔洞、透明度与亮度蒙版、挖空和转换函数。
`quantapdf.native_device_plan` 覆盖 2048×2048 及多一列的面积边界。

### A2 有序 Scene 的路径描边

普通路径在构造时冻结各点，在绘制时冻结画笔、颜色、虚线和当前裁剪。Source
负责 q/Q 与 BT 前后的状态，IR 独占命令和虚线数组。组合绘制先填充再描边，
填充的隐式闭合不能改变开放描边的端点。保留原始中心线到设备计划已知时，
才能按物理像素解释零线宽、圆弧和曲线误差。

C11 编译一次只借用一个画笔和中心线，复用同一块记入页面内存预算的临时轮廓空间。
轮廓按非零绕数合并为一次绘制，与普通 Fill 共用边、采样、Clip 和合成预算。
编译结束即释放临时空间，执行阶段不保留其指针。任何不支持的几何、超预算或
分配失败终止该页，保留首个错误且不发布位图。无需新渲染后端或页面级中间图。

- 普通 Scene 支持 `S/s`、`B/B*`、`b/b*`、Gray/RGB/CMYK、独立的 `/CA`、三种端帽与连接、
  斜接限制、折线和三次曲线的实线与虚线、零线宽。正线宽保留亚像素覆盖。将已冻结的点
  逆映射到绘制时画笔坐标系，轮廓再随画笔映射回页面，避免把非均匀缩放当作单一线宽。
- 虚线按画笔坐标系的弧长计量。每个 `m` 重置相位，直线、`c/v/y` 和闭合边连续推进。
  三次曲线的弦长和控制多边形长度给出弧长下界与上界。按曲线数和参数区间分配
  细分容差，整笔上下界的差值预算取折算回画笔空间的 1/512 像素与最短正虚线项的
  1/64 中较小者。仅对包含虚线断点的区间二分求参，再用 de Casteljau 算法截取
  原曲线。这样既保留断点切线，也避免测量细分点产生额外的连接或端帽。
- 虚线发丝线在用户空间计量，在页面空间按相同参数切分并展开轮廓。仿射变换与
  曲线切分可交换，端帽和连接使用变换后的切线。这样在非均匀缩放、反射和斜切下
  仍保持一个设备像素宽。误差界和验证方法见[描边几何](conformance/native-polyline-stroke.md)。
- 每笔最多 1024 条输入命令、64 个虚线项、65536 步虚线计量与推进。三次曲线细分
  深度最多 16 层，轮廓仍受页面边及采样预算约束。内部驻点、部分退化连接、
  软蒙版组内描边仍不支持。
  TeXample 与三分支样例保留专用内核，由 Source 明确标识。普通 Scene 不按页面大小或
  绘制数量选择这些内核。回退该增量需同步还原 Source、编译器及其行为测试。

公开用法见 [SDK 区域与透明度示例](native-sdk.md#page-regions-and-transparency)。
`quantapdf.native_graphics_state` 用独立颜色期望检查 Normal 和 Multiply 的叠色、
图像软遮罩、显式白色、零透明度和位图生命周期。另取六份生成 PDF，在三种 DPI、
两种像素布局、五个区域和四个方向上与对应整页像素逐字节比较，共 720 次。
独立用例在 2880 DPI 检查 1280×960 整页，在 5760 DPI 检查 2560×1920 整页
超限及 80×80 区域的全部像素。
`quantapdf.native_graphics_state_oom` 对区域渲染的每次 C11 分配注入失败，
检查空输出与账本。`quantapdf_native_device_ir` 检查改变原请求不会改变已准备的区域。
`quantapdf.native_cubic_fill` 用已知弧长公式和手工截取的实线片段逐像素核对虚线。
`quantapdf_native_device_ir` 另检查小数 DPI 下的 RGBA 区域、轮廓边数恰好够用和
少一条边，以及整段落入空隙时的几何校验。`quantapdf_native_stroke_polyline`
覆盖折线、曲线、零长度虚线、端帽和连接的 C11 数值测试。

## 单一执行模型

```mermaid
flowchart TD
    F["PDF bytes"] --> D["Document: qpdf objects"]
    D --> S["Ordered page scene"]
    C["Composer commands"] --> S
    S --> R["Native C11 raster"]
    R --> B["Owned bitmap"]
    D --> W["PDF writer"]
    C --> W
```

Document 中已解析、已解密的 qpdf 对象是文件结构的唯一权威；Graph/快照是确有用途的
投影，不再发展另一套文档权威。渲染直接消费所选 Page/Resources，不为调用另一个
旧接口而重新序列化、重新打开同一个 PDF。

一个内容解释器按源顺序处理 graphics state、文本、路径、图像和 Form 调用。
字体解码是解释器的服务，不在第一次 BT 时换成另一套受限内容状态机。
Scene 保存真实绘制顺序及每次 paint 的 CTM、Clip、颜色和资源引用；编译器按操作类型
处理，不按“三笔/四笔、正序/反序、某一原件”选择 profile。

Renderer 使用同一套几何、采样和合成实现。Form、透明组和 pattern 所需的中间表面
属于这些功能本身；不通过另一个 renderer 或整页重绘来绕过缺失功能。图像保留完整
仿射 placement，不能把旋转后的轴对齐包围盒当作原图拉伸区域。

失败在原位置结束当前操作。只在 C 边界转换一次实际 backend 错误；保留错误原因。
临时对象随作用域释放，成功结果在完成后发布；不为继续使用一个失败操作构造恢复层。

## 实际欠缺与工作包

| 工作包 | 当前事实 | 要补的功能 | 优先级 |
| --- | --- | --- | --- |
| A1 API 与执行模型 | C11 facade、Context/owner、qpdf backend、native renderer 已存在；版本包装和多层准入仍多 | 一套当前 API；删除兼容 factory/provider/record 协商；直接复用打开的文档；统一所有权、错误和脚本失败行为 | P0 |
| A2 通用内容、路径与坐标 | 普通 Scene 支持填充、描边、曲线虚线、发丝线、组合绘制、动态 Clip 图、整页和区域 RGB/RGBA、直角旋转与小数 DPI | 退化连接、独立内核区域渲染和更大页面 | P1，功能实现首先推进 |
| A3 字体、文本与提取 | TrueType 子集与轮廓复用、WinAnsi 与符号 TrueType、CID FontFile2、内嵌横排 CMap 与继承、31 种预定义中日韩横排编码、Windows 字体查找与缺字替代、页面和 Form 中的多字体、仿射填充与描边、透明文字挖空、隐形文字和字形裁剪 | 纵排、更多字体和编码、其他平台的系统字体、提取/搜索/选区几何 | P1 |
| A4 图像与色彩 | Gray/RGB/CMYK 路径、填充文字、内联图像和独立 stencil 绘制与提取，支持多位深 RAW/Flate、顺序与渐进式 JPEG、Indexed 基色、仿射、插值、颜色键、显式位图遮罩及灰度图像 SMask（含 DeviceGray／RGB／CMYK 与 Indexed Matte），具体范围见上文 | ICC 色彩管理、其他 Indexed 基色、扫描图像、其他色彩空间和 JPEG2000 内嵌 alpha | P1 |
| A5 Form、透明度与外观 | 普通 Form 及嵌套调用、独立 `/ca` 与 `/CA`、五种非 Normal 混合模式、Alpha 及 DeviceGray／RGB Luminosity 矢量遮罩组，支持四类标量 `/TR` | 透明组、更多混合模式及绘制类型、其他遮罩色彩空间、pattern/shading、annotation/widget appearance | P1 |
| A6 文档操作、编辑与生成 | 打开、页面操作、编辑、导出、Composer、安全观察等已有实现，完整回归未纳入当前门禁 | 以当前 API 接通并验证 open/read/edit/export/merge/compose；修正文档树与 writer 语义；简化失败编辑；保证生成文件的实际行为 | P1 |
| A7 Beta 测试、文档与交付 | 当前 native CI 全绿；旧验收文档过时，CI 没有 SDK 发布产物 | 当前功能矩阵、已有 SDK 回归迁移、真实文档集合、发布包/清单/许可/校验和、对应平台运行结果 | P0，与功能并行 |

### A1：直接 API 与失败行为

- 保留 C11 入口作为外部调用方式，qpdf/C++ 与 C11 像素内核继续各司其职；这不冻结
  任何现有名字、参数、结构布局、枚举值、package target 或所有权形式。
- 合并重复工厂和带版本的入口，去掉 append-only、MIN_SIZE、旧 ABI 适配和迁移模式。
  版本标识只说明构建身份；导出清单只对应当前头文件，可随 API 一起更新。
- 取消“为保持历史而保留”的 profile/provider 分支；当前 Source 不再重新打开已有文档。
- PDF 解析错误、缺失实现、文件 I/O、解码或分配失败在真实操作点直接返回/抛出；
  C 入口转换一次。内部遵守已声明的调用条件，不逐层重复检查或代替调用方修复参数。
- 脚本执行原生命令失败即退出。缓存复用相同输入的正常构建，不通过换版本、换后端、
  换工具或执行探测工程来“恢复”一个失败构建；清理现有自动 retry 和重复退出码包装。

### A2：从固定样例路线变成通用页面

- 有序操作容器取代固定四笔数组/精确顺序分类；取消把 4 paints、64 glyphs、512 edges、
  8M samples 等实验常量当作能力边界。先实现合适容器和算法，再删除相关限制。
- 同一个解释器处理路径、text state、image、资源和作用域；paint 保存定义时的状态。
- 覆盖 fill/stroke/combined paint、dash、hairline、cap/join/miter、退化路径、任意
  affine CTM、曲线与 nested Clip。保留正确的 glyph∩Clip 覆盖语义。
- 一处页面坐标模型服务 render、text、annotation：Media/Crop、负原点、Rotate、
  UserUnit、一般小数、任意请求 DPI。普通 Scene 可选择整页或区域 RGB/RGBA。
- 处理旧 #360 的真实尺寸错误：`2.375/12.375`、`UserUnit=7` 的数学宽度应产生
  70 像素，而不是 71；测试原始十进制与整页结果，不增加 epsilon 兼容模式。
- 通过可用内存和实际操作决定成功/失败，必要时采用 tile/band/span 算法。
  不能让增加真实绘制次数自动变成“unsupported profile”。

### A3：真实 PDF 文字

- 复用现有字体/轮廓代码，验证多字体、多 Text object、Tj/TJ 与完整 text state 的组合，
  包括字距、位置矩阵、旋转、文字渲染与文字 Clip。
- 明确标准字体、嵌入 TrueType、CID、Type1/CFF、Type3、纵排的逐项状态；完成常见
  TrueType/CID 后继续扩展其余类型，不把一个 Roboto 样例当作整体字体覆盖。
- 原 PDF 按其编码、glyph 与 advance 解释，不对导入 PDF 重新 shaping。
  Composer 的 Unicode shaping/换行是创建文字功能，单独实现。
- ToUnicode/Encoding/CMap、提取、搜索与选区坐标通过实际文件测试；CJK 是明确用例。
  字体缺失/未实现就返回具体错误，不做猜测式字体替换回退。

### A4：真实图像

- 继续补足 RAW/Flate 和 JPEG 的色彩空间、位深及 Decode/predictors 能力。
- 再补扫描 PDF 的 CCITT/JBIG2、JPX，及 ICCBased/Lab/Separation/DeviceN 等色彩路径；
  解码和色彩转换按明确 PDF filter/color space 分派，不轮流尝试 codec 猜格式。
- Inline image、stencil、SMask 与 alpha 在正确坐标和合成模型中工作。
- 已有库能提供的 codec 作为明确依赖集成；不为重新造 codec 延后 PDF 功能。

### A5：复用通用绘制来做复合图形

- Form 调用保存/恢复状态，使用对应 Resources、BBox 与 Matrix；复用同一解释器与 Scene。
- 实现 ExtGState 的 alpha/blend、isolated/knockout group、soft mask 及所需合成空间。
- 实现常见 tiling pattern、axial/radial shading，再扩展其余 shading 类型。
- Annotation/widget 的 AP 使用同一 Form/paint 路径；包含表单值后的外观更新与 flatten。
  写出 AP/透明度字典不代表 native renderer 已完成这些像素。

### A6：验证已有文档能力并补具体缺口

- 让已解密的打开文档直接参与渲染/提取，不因保存了密码字符串就拒绝 render。
- 页面选择、crop/trim/split、合并、注释/表单编辑、导出和 rewrite 用真实输出重开验证。
- 页面树的 Parent/Count、资源引用和 writer 更新由实际操作正确维护；不另造一层
  通用验证平台来代替实现这些语义。
- 编辑可以在私有工作文档上执行，失败就结束并释放它，成功输出新结果；不建立
  多层 undo/自动修复/失败 session 恢复协议。
- Composer、字体子集、SVG/导航等按实际支持项回归；分别报告“能写出”与“能渲染”。
- 增量保存、签名生成/验证、PDF/A/UA、OCR 是后续功能，不假定现有实现已认证。

#### 页面内容编辑

应用通过现有 `quantapdf_pdf_edit` 按绘制顺序枚举、移动、删除、替换顶层对象。
同一个图片或 Form 可在多页、多处绘制，因此编辑目标是本页的一次绘制。直接改写
共享资源会影响其他引用，覆盖绘制又会让原文字继续被提取。这里用 qpdf 内容回调
定位原指令，移除目标绘制，保留影响后续对象的文字状态。移动量通过页面几何与
当前变换换算。替换复用 Composer 的字体、换行和图片写入能力，以独立资源的 Form
放回原绘制位置。内容流与资源字典准备完成后一次发布到工作页。

代价是每次操作重新解析当页，替换会增加 Form 资源。单对象删除与替换不保证清除
历史数据。旧调用无需迁移，应用可直接丢弃编辑会话并重新打开
源文件。新增入口、导出清单与后端分派可一起撤回，已保存的结果仍使用标准
PDF 结构。具体限制与调用示例见 [SDK](native-sdk.md#page-content-editing)。

#### 按位置选取对象

边界框无法排除字形空隙、裁剪和图片蒙版，比较前后颜色也无法区分同色重叠对象。
因此命中查询在读取当前工作页时把每个 IR 绘制操作映射到顶层编辑索引。一个文字块
可能产生多次绘制，Form 的子对象归属调用它的那次绘制。C11 渲染层沿用区域渲染的
采样相位和预算，在单个像素上分别计算各次绘制的透明度，保留最后一次有覆盖的索引。
普通渲染无需构建索引。命中查询不持久缓存页面，每次重新读取当前内容，避免编辑后
返回过期对象。当前适用范围是可以同时枚举和进行原生区域渲染的页面。

应用仍可按顺序枚举对象。撤回位置查询时可单独移除查询入口、导出项、索引映射和
单像素采样分支。现有内容编辑调用与保存格式均无需迁移。

#### 嵌套 Form 的单次调用编辑

同一 Form 可在页面或另一个 Form 中被重复绘制。资源名或对象号无法区分这些
调用。保留顶层命中接口，新增路径接口，逐层记录本次调用在父内容流中的顺序。
深层命中沿用原生采样。qpdf 解释每个 Form 时记录父索引，各绘制操作共享路径
前缀，采样结束后只展开命中的一条路径。软蒙版内部绘制不参与选取。

修改时沿选中的路径解析资源和矩阵，保留每层裁剪框。缺少资源字典的旧式 Form
按现有读取规则使用页面资源。自内向外复制选中的流，分离资源字典并仅改写对应的
一次 Do。最后一次性替换工作页。这样可保留其他共享调用，代价是增加副本和资源
引用。编辑链受 8 MiB 解码预算和 32 层 Form 上限约束。带结构树标识的 Form 暂不
复制，避免产生重复结构引用。

应用可继续使用顶层接口。需要回滚时停止使用路径接口并丢弃未保存的工作会话。
保存的副本使用标准 Form 资源，无需转换。参数和示例见
[嵌套编辑](native-sdk.md#editing-inside-a-form)。

#### 同页多文字框重排

页面绘制顺序未必等于阅读顺序，原文字宽度也不能确定可排版的区域。应用通过
`quantapdf_pdf_edit_reflow_text` 按阅读顺序传入文字对象路径、页面显示坐标框、
UTF-8 段落和单一字体样式。复用 Composer 的 TrueType 字宽、换行、子集与
ToUnicode 写入。每行按当前框的实际宽度排版，优先在空格处断行，超长单词和
连续中文按 Unicode 标量换行。框用尽时整体报错，应用可扩大区域或减小字号后重试。

逐个调用替换接口会留下中间状态，还会把文字对象变成 Form。这里先按路径前缀
合并选择，解析并核对全部目标，再按原绘制顺序重写内容流，最后一次性发布工作页。
各框共用本次嵌入的字体，空框保留空显示指令以便复用原路径。连续编辑时整体替换
独立的图形状态块，只在最后一次直接引用移除后释放工作资源字典中的本次会话绑定。
原文件的资源可能有隐式使用者，因此仍保留。此策略不保证清除历史数据。

代价是每次重排都需校验所选分支并创建字体子集。每次最多 1,024 框，文本按每行
一项矩阵和一次文字显示的 9 个词元保守折算，输入上限为 111,111 字节。所选分支与
页面共用 8 MiB 解码预算。框只限定基线和字宽，原裁剪仍然生效。应用可继续使用
单对象接口，撤回新增入口和导出项无需转换已保存的标准 PDF。未保存时可丢弃
工作会话。参数与示例见[多框重排](native-sdk.md#reflowing-text-across-frames)。

#### 段落候选与跨页重排

普通 PDF 往往只记录字形位置。为了让应用能查看并修正分组，新增只读的
`quantapdf_pdf_edit_detect_paragraphs`。结构化文字解释器提供基线、字宽、字体和
颜色，现有绘制索引提供每次 Form 调用中的对象路径。按内容流顺序检测水平文字，
同一行相邻对象和左边界接近、行距相近的对象可归入同一段。不同字体、字号或颜色
分段。保留单个文字对象的完整性。多栏、表格、标题和跨页衔接仍需应用判断。

跨页依次提交会造成前几页成功而后续页面溢出。为此
`quantapdf_pdf_edit_reflow_pages` 先校验所有页与路径，统一布局和嵌入字体，再用
现有编辑事务记录各页的资源与内容并一次提交。单页接口复用同一路径。总预算沿用
原有上限，代价是同时保留选中分支直到事务完成。调用方控制页面顺序、文字框和
样式。无需迁移旧调用，撤回新入口时可以继续使用手工选框与单页编辑。

#### 显式导出涂销副本

普通快照保留可搜索文字、矢量、共享资源及文档功能。覆盖绘制可能保留可提取原文，
原地删对象也可能留下旧字体、共享图像和历史版本。两个独立导出入口都从空白文档
重建全部页面，应用显式选择输出方式。两者都不复制原目录、元数据、附件、加密和
历史版本。新文件的访问保护由调用方负责。

`quantapdf_pdf_edit_export_redacted` 沿用原生页面解析和绘制顺序。文字解析器只为
此导出记录保留字形的轮廓、位置和 Unicode。字格与轮廓控制点的联合包围框碰到
选区就移除整个字形。每页重新编号并生成无指令的 TrueType 字体和映射，每个图像
实例只写回清除选中采样后的像素。等尺寸透明通道同步清除，全透明位置也清除颜色。
Windows 系统替代字体和内嵌字体按实际字体分别重建。只接受保留字形的
[`OS/2.fsType`](https://learn.microsoft.com/en-us/typography/opentype/spec/os2#fstype)
为 0 或 8，并保留该值。字体许可仍需单独核实。

路径先减去选区并集，再按余下矩形裁剪各子路径。对跨边界的三次曲线做二分，
仅在交点附近用短线近似。正宽描边复用 C11 描边轮廓后再裁剪。同一绘制的片段
按原填充规则一次填色，避免相交选区重复混色。保留支持的透明度和混合模式，
可把单次矩形绘制的简单软蒙版归约为裁剪范围和透明度。代价是曲线交点和
描边边缘可能略有变化。

非矩形裁剪和多层矢量软蒙版可能在资源中保留被选中的轮廓。导出时分别裁切
绘制和裁剪路径，按绘制引用筛选资源并重新分配编号。把连续的 `W`、`W*` 交集
展开为有序列表，保留软蒙版各分支的顺序、挖空、透明度、亮度及数值型转换。
不复制采样表或计算器程序。每个根节点沿用 1,024 次访问上限，重复写入的裁剪
命令计入单页工作量。测试会把导出后的软蒙版单独应用于新色块，验证选区内
没有留下原轮廓。文字裁剪、依赖设备的零宽描边、不支持的转换函数或超出预算
时整次失败，应用不会收到部分页面或自动转成图片的文档。

两种导出共用表单预检。遇到注释数组时，先将当前编辑状态序列化到私有副本，
在副本上展开受支持的控件外观，移除空数组和无正常外观且明确零边框的链接。
这会增加快照的峰值内存，但保留源编辑会话中的控件。拒绝 XFA、要求动态重绘
的文档、需要生成新外观的控件和无法确认显示结果的注释，避免只导出占位页。

每次仅持有一页原生 IR，由后端统一释放。Composer 同步借用重建后的绘制记录和资源，
新文档只导入独立生成的页面。这样可以继续检索文字和编辑路径，代价包括字体微调
丢失、颜色舍入、Form 展开、对象索引变化以及对页面类型的限制。测试检查删除黑框后
的绘制结果、实际字体字形数、Unicode 映射、共享图片各自的像素以及后页失败时的
会话完整性。区域外仍可能有其他副本、同色字或被覆盖的文字，须逐项审查。

只需要视觉副本时显式调用
`quantapdf_pdf_edit_export_redacted_raster`，在原生渲染后的像素上涂黑指定区域，
再以尺寸和不透明 RGB 数据生成新的图片型 PDF。未指定选区的页面也走同样的重建
路径。选区向外取整并多覆盖一个像素，代价是边缘精度、全文搜索、矢量和交互能力
丢失。预检后仍无法原生渲染的页面会使整次导出失败。测试核对解码后的
像素、附件和元数据、普通快照独立性及跨页失败行为。

两个入口均不修改源文件和当前编辑状态。原文仍存在于原文件和普通快照中，应用须检查
选区覆盖并单独保存导出结果。停止调用即可回滚，已有图片副本无法恢复可编辑文字。
接口与边界见[原生导出](native-sdk.md#exporting-a-redacted-native-pdf)和
[图片导出](native-sdk.md#exporting-a-redacted-image-copy)。

### A7：按承诺功能发布

- 将旧 SDK 中仍有产品价值的测试迁入现有测试组织，按新 API 修改；不重新建立
  installer/consumer 工程，不使用已移除的 PDFium，测试数可自然增减。
- 每项能力分别记录：代码存在、当前测试通过、真实文件通过、目标发行包通过。
  未执行的测试、私有原语或一份格式错误预期都不能当作完整公开功能。
- 使用可在仓库复现、可分发的文档，包含正常多笔绘制、中文/多字体、扫描图像、
  透明图形、页面几何与编辑后的重开。旧 #271/#336/#343 的未入库/来源未确认样本
  不计入现有覆盖，也不作为实现核心功能的前置条件。
- LLVM/LLVM-MinGW、ccache 与 curl 保留；CI 命令失败立即失败。发布包包含当前
  header/library、实际依赖、CMake target、许可、构建身份和校验和。
- 统一 README、SDK 合同、能力表和实际测试注册；没有历史 API/ABI 兼容承诺。

## 实施次序与 Beta

先做 A1 的接口/执行模型清理，并以 A2 的一般页面操作流替代 profile 枚举。
随后优先让常见文字与图像通过 A3/A4 接入；A6 的已有 API 回归、A7 的文档/交付同步推进。
A5 使用已经通用化的解释器和 raster 完成复合图形，不另开新后端。

开发者 Beta 的最低有用范围是：清晰的当前 API、正常多笔页面、常见嵌入文字与图像、
基本文档导出/合并与生成、对应实际文件测试和可用发行包。发布能力表明确排除尚未
实现的字体、透明度或高级 PDF 特性；无需等所有后续功能完成。
面向普通 PDF 的阅读/渲染 SDK 则需要补齐常见 Form、透明度、字体与扫描图像。

每个实现 PR 完成一个可用功能或删除一组实质冗余，记录当前 HEAD 的实际结果。
不再为了一个绘制排列追加一个“私有 Source → 私有 compiler → public qualification”
三段 issue 链，也不再以旧 API 不变或固定测试数量作为验收目标。

## 关闭旧 issue 的归属

旧 issue 因规划被替代而关闭，不表示未实现功能已经完成。历史正文和 CI 证据保留。
本轮不重新拆出一批阶段 issue；A1–A7 是当前统一工作清单。

| 旧项 | 新归属 |
| --- | --- |
| #145 #154 #208 #213 #214 #360 #530 #570 #580 #584 | A2，文字/图像/复合图形分别归 A3/A4/A5；不继承旧阶段约束 |
| #427 | A4，已有 RAW/Flate 是基础，通用图像功能继续实现 |
| #146 #149 #153 | A1/A6，保留具体文档/writer 问题，停止兼容性迁移门禁 |
| #160 | A6 后续增量保存功能 |
| #233 #271 #336 #343 | A7，实际文件、几何回归与来源记录 |
| #161 #169 | 并行处理与语言绑定列入 Beta 后续；不以旧 ABI 或生成框架为前提 |
| #155 #157 #158 #162 #163 #164 #166 #167 #170 #172 #174 #175 | 原反射/arena/plugin/schema/index/cache/隔离宿主/服务/观测/协商/工作流/事件平台规划撤出当前产品路线；必要的所有权和首个错误信息直接在功能内实现 |

进程隔离、HTTP/分布式服务、事件总线和工作流属于使用 SDK 的宿主；当前不在 PDF
内核重新设计这些平台。是否恢复这些集成，取决于以后的具体产品需求。
