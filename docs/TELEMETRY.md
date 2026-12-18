# Hardware readings in LiteDock

LiteDock reads usage through Windows on an existing background thread. A missing
value is shown as a dash. For a supported primary NVIDIA adapter, the app can
optionally load the official driver-provided NVML in System32 to read GPU
temperature and dedicated VRAM usage. It does not install a driver, start
`nvidia-smi`, request elevation, or guess which sensor belongs to which GPU.
If NVML reports several NVIDIA adapters, temperature and VRAM remain unavailable
until the app can match a sensor to the named adapter.

- [NVIDIA NVML: device queries](https://docs.nvidia.com/deploy/nvml-api/latest/api/group__nvmlDeviceQueries.html)
- [AMD ADLX: GPU Temperature](https://gpuopen.com/manuals/adlx/adlx-sdk-references/adlx-interfaces/performance-monitoring/iadlxgpumetrics/gputemperature/) is an official future route; not included in this build.
- [Windows ACPI thermal zones](https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/passive-and-active-cooling-modes) are OEM-defined and may represent a chassis or thermal zone.
  LiteDock does not label a zone temperature as CPU package temperature.

GPU usage percent is the busiest engine found in Windows PDH, not VRAM utilization.
CPU amount is percent times the visible logical-processor count; it is not
a count of active threads or a frequency.
