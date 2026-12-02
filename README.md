# xcore, Linux side (A55)

This repository is one part of a larger workspace. To build it, use the yocto repo:

This is a demonstration project and is not actively maintained. Questions, feedback, and bug reports are welcome, but there is no guarantee that issues will be addressed or pull requests merged.

The source code was written by the author. Function header documentation was generated with an LLM (Claude) and reviewed by the author.

| Layer | Path | Target | May use |
|---|---|---|---|
| Application | `src/app` | `app_common`, `xcore_heartbeat`, `xcore_service` | `xcore.h` |
| Middleware | `src/middleware` | `xcore` | `rpmsg_dev.h` |
| Driver | `src/drivers` | `rpmsg_dev` | kernel `rpmsg_char` interface |

- Each layer exposes public headers in its own `include/`; the layer above gets only those.
- A layer includes only from the layer directly below it. The driver headers are not on the application's include path.
- `rpmsg_dev` moves raw bytes. `xcore` owns the wire format, validation, callbacks and send framing.
- Programs: `heartbeat` (critical) and `service` (telemetry, crash report and later commands).
- Build parameters (CMake cache variables) (the service ones were `DATA_RPMSG_*`): `RPMSG_NAME`, `HEARTBEAT_RPMSG_*`, `SERVICE_RPMSG_*`, `XCORE_RPMSG_CTRL_PATH`, `MSGQ_DEPTH`.
