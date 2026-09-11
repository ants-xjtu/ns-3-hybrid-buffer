# AI workload switch drop summary

Every simulation run writes `switch-summary-<SimName>.csv` in `OutputDir`
(or the working directory when `OutputDir` is empty), with one row per spine
and leaf. The summary is written after the simulation stops, before teardown.

`TrafficManager::Stats` maintains cumulative arrival and drop counters in memory.
The CSV contains arrival/drop packet and byte counts, SRAM/DRAM/AQM drop packet
counts, and `drop_rate = dropped_pkts / arrived_pkts` as a fraction. The rate is
empty for a switch with no arrivals. Arrivals include packets rejected by admission
control and retransmissions entering the TM, but exclude internal buffer migration.
These are local MMU statistics, not end-to-end loss or device/queue-disc drops.

The executable defaults to `EnableTracing=0` and `EnableDropTracing=0`: it does
not write per-event MMU statistics or device/queue-disc drop diagnostics. FCT/JCT
and the final switch summary remain enabled. To investigate individual events,
enable `--EnableTracing=1` and/or `--EnableDropTracing=1` explicitly.

```bash
./ns3 run hybrid-buffer-test-leaf-spine-ai-workload -- \
  --SelfTest=0 --Workload=alltoall --MessageSizeBytes=4096 --StopTimeMs=5 \
  --OutputDir=results/ai-switch-summary --EnableTracing=0
```

The existing batch runners explicitly set the MMU tracing option; pass
`--enable-tracing=0` (or set `ENABLE_TRACING=0`) to suppress MMU CSVs when using
those runners. Each run still receives its own final switch summary.
