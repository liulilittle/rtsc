# Diagnostic counter audit

The diagnostic pipeline has four required stages for an operational counter:

1. production state or getter;
2. session snapshot copy;
3. formatted output;
4. a test assertion that distinguishes the field from neighboring counters.

The CLIPRDR server write-failure counter added in batch 923 satisfies all four
stages: `CliprdrServer::format_data_apply_fail_count()`,
`FillCliprdrCounters`, `FormatSessionDiagLine`'s `apply_fail=`, and the server
diagnostic formatter test. Existing RDPDR, RDPSND, RDPGFX, GUI clipboard, and
audio rejection counters were checked with the same four-stage rule.

No counter-consumption omission was found in this audit. Live console wrapping
and desktop rendering of long diagnostic lines remain unverified.
