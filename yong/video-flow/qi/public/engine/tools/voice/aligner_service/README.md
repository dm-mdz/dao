# WhisperX 本地对齐服务

直接依赖上游 [WhisperX 3.8.6](https://github.com/m-bain/whisperX/tree/v3.8.6)，用于产生词字时间证据，不是读音裁判。公共工具只给接口和示例；地址、运行目录、模型选择、授权账户信息放机器 private。服务生成的数据留外部项目或运行目录。

1. 确认设备和已有 Python；在外部运行目录建立独立 venv，安装本目录 `requirements.txt`。Windows 大模型与依赖缓存使用非 C 盘目录；显式设置 `UV_CACHE_DIR` 或 `PIP_CACHE_DIR`。
2. 填外部配置，单独运行 `service.py prepare --config <配置>`。下载 ASR、语言对齐模型和句子数据，成功后才写 `prepared.json`，记录实际模型提交和依赖版本。下载可用显式 `hf_endpoint`；不自动换镜像。
3. `service.py status --config <配置>` 区分 installed/prepared/running；prepare 不证明推理成功。`service.py serve --config <配置>` 只用本地已备资源，没有下载回退。
4. `service.py infer --config <配置> --audio <16k单声道PCM16.wav> --output <新证据.json>` 可直接本地试点。真实服务队列用下面 HTTP 接口，批末释放自己服务中的模型。

示例值不表示已在当前机器准备或验证：

```json
{
  "schema": "local-aligner-config/1",
  "runtime_dir": "<runtime_root>/aligner-runtime",
  "input_root": "<video_root>/episode-audio",
  "model": "Systran/faster-whisper-small",
  "alignment_model": "jonatasgrosman/wav2vec2-large-xlsr-53-chinese-zh-cn",
  "language": "zh",
  "device": "cpu",
  "compute": "int8",
  "host": "127.0.0.1",
  "port": 8769,
  "max_duration_seconds": 600
}
```

模型可以显式设置 `model_revision/alignment_model_revision`。prepare 用模型仓库当前声明，不从语言名猜授权；模型许可需随实际部署记录核对。服务默认 loopback；若显式绑定 LAN，必须指定 `token_env`，所有请求带 `Authorization: Bearer ...`，秘密不进命令行。

已离线下载的官方句子数据可以用 `nltk_archive` 与 `nltk_archive_sha256` 显式指定，prepare 先核摘要并检查 ZIP 路径再解包；摘要应对照 NLTK 官方数据索引，不关闭下载器的地址安全检查。推理仍仅用 prepared.json 指定的本地模型与句子数据。

| 接口 | 合同 |
|---|---|
| `GET /health`、`GET /status` | 模型、语言、设备、精度、prepared、running、busy；最大并发 1 |
| `POST /jobs` | `{requestId,audio_path,audio_sha256}`，也接受 inputs 包住音频字段；同 requestId 同输入返回原任务，变输入拒绝 |
| `GET /jobs/<id>` | `status` queued/running/completed/failed/unknown；兼容 `state` completed 映射为 succeeded；成功含同源 outputUrl |
| `GET /outputs/<id>.json` | `voice-evidence/1`；不自动导入媒体轨道 |
| `POST /start`、`/stop`、`/restart` | 带 requestId 或兼容管理器的 request_id；立即返回 id/operationId 后异步控制。stop 卸载模型保留 HTTP，不杀共享进程 |
| `GET /operations/<id>` | 已完成管理操作，state succeeded |

重启时在途任务为 unknown，继续占容量；不自动重发或宣称失败释放。查明旧进程和输出后才可由维护者处理原任务。队列中有 queued/running/unknown 时禁止控制服务，不因一个调用者批末结束打断别人。

输入必须在配置的 input_root 内，验证 WAV 内容 SHA、格式、时长，推理后再次核 SHA。服务不上传声音。证据可用 [配音与对齐器卡](../../../../qi-voice.md) 绑定已审文稿；技术成功、实际听辨与用户接受分别记录。
