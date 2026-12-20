# 执行框架

入口 `workflow.py` 提供 doctor、create、run、status、revise、replace-scene、snapshot、verify、restore、bundle。以 `--help` 查看参数。

项目清单负责媒体和时间线契约，`engine/project.py` 管理状态与局部重建，`engine/media.py` 管理 FFmpeg，`engine/archive.py` 验证内容对象并恢复外部项目。框架不管理账号、远程仓库、风格或定时周期；维护采用道层约定，用户要求时才提交，周一专项校对由用户自行触发。

按已采用成品交接时，`workflow.py bundle --manifest <revision-assets.json> --root <本期目录> --target <新的库外交接目录>` 只沿 manifest.output 的 inputs 反向收集依赖；`--output <资产ID>` 可显式选另一成品。源文件及每条输入摘要必须匹配，缺件、过期绑定、环、链接跳转或凭据文件名均阻断，不扫描或复制整个制作目录。

`--manifest-only` 只输出 `bundle.json` 与可携带的 `revision-assets.json`，明确 media_copied=false，不冒充素材已经交付。实际复制包保留验证后的 SHA 和相对路径，可用 `revision.py verify <包内revision-assets.json> --root <交接目录>` 复核。默认拒绝覆盖、与输入根交叠或写进管理库。

旧版本或共用素材在其他已明确目录时，给 `--roots <库外JSON>`，内容为 `{ "historic": "<旧素材根>" }`，相关资产写 `root_id:"historic"` 与该根内相对 path；未声明根不读取，导出清单不携带实际绝对路径。源工程引用是数据文件中的内容，不会自动重写；交接方依导出依赖清单重新关联工程内路径后另行验证可打开性。清单完整、文件哈希通过和原生工程已验收是不同事实。

项目目录、成片、原声及私人快照存放在管理库外。先运行 doctor，再对具体项目做验证；技术通过与视觉、听感和用户验收分开记录。
