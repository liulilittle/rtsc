===== 证据来源台账 (provenance ledger) for E1/E2 audit conclusions =====
written_at=2026-12-02 02:03:29

Per parent instruction: every conclusion must name the build it came from and whether
the exe/lib mtime is same-batch as the source it claims to test.

--- RULE: I no longer write product files. Mutations go to evidence/batch942-audit-b/mut/ ---

## E1 conclusions

### E1-C1  win32_front_buffer_is_a_complete_frame = OK, not SKIP
  evidence file : verify-e1-ui.txt (31,636 B, 01:38:48)
  binary used   : rtsc_ui_tests.exe (552,960 B @ 01:38 era; current 585,216 B @ 01:43:36)
  source state  : src/ui/window_win32.cpp @ 01:35:50 (E1 P1-final), identical to
                  evidence/batch942-exec-e1/mut/window_win32.p1green.cpp (byte-equal, 85,725 B)
  same-batch?   : YES at the time of run (lib rtsc_ui.lib @ 01:43:35 ... exe 01:43:36)
  CAVEAT        : binary has since been rebuilt by other work; the win32_* structural
                  tests read PRODUCT SOURCE at runtime, so current-source re-run is the
                  authoritative form. Re-verified OK in the 01:43:36 exe run.

### E1-C2  A-3 D2D fallback keeps the last frame
  evidence file : verify-e1-a3.txt (1,499 B, 01:49:17) + verify-a3-probe.exe (01:47:41)
  probe build   : product src/ui/window_win32.cpp + variants/window_win32_d2d_probe_fail.cpp
  IMPORTANT     : the stored variant is MISSING D2dPresenter::Draw() (product has it at
                  window_win32_d2d.cpp:335). I injected it into a TEMP copy to link.
                  => the shipped variant cannot be rebuilt as-is; evidence chain defect.
  result        : FAIL_AFTER=2 -> far=255,0,0 patch=0,255,0 kept_last_frame=1 EXIT=0
                  no env var   -> kept_last_frame=0 (swap chain invisible to GetPixel, W5)
  same-batch?   : YES, probe exe 01:47:41 built from window_win32.cpp @ 01:43:30

### E1-C3  my earlier "A-3 not fixed" alarm was WRONG (self-correction)
  cause 1: ran d2d_fallback_probe_p1.exe WITHOUT RTSC_TEST_D2D_FAIL_AFTER
  cause 2: Copy-Item preserved mtime -> ninja skipped rebuild -> stale binary
  lesson : both are "restore/verify needs proof" failures, same class as the GBK incident

## E2 conclusions

### E2-C1  suites green
  evidence      : verify-e2-rtsc_view_tests.txt (18,958 B, 01:51:14)
                  verify-e2-rtsc_graphics_tests.txt (42,234 B, 01:51:15)
                  verify-e2-rtsc_present_path_tests.txt (1,494 B, 01:51:15)
                  verify-e2-rtsc_surface_tests.txt (3,914 B, 01:51:16)
  results       : view 79/7889/0 ; graphics 175/6544/0 ; present 5/22/0 ; surface 20/945/0
  re-run 02:0x  : view 79/7889/0 ; present 5/22/0 ; surface 20/945/0  (unchanged)
                  files: recheck-e2-*.txt
  same-batch?   : originally run against view.cpp @01:45:40-era build.
                  Re-run against 02:00:04 exe confirms the same numbers, so the conclusion
                  is not an artifact of one specific build.

### E2-C2  fit is truly equal-ratio (proved by MY mutation)
  evidence      : my-mut-e2-fit.txt (RED: 11 failing / 227 failed checks, 01:54:59)
                  my-mut-e2-fit-restored.txt (GREEN 79/7889/0, 01:55:30)
  HOW           : mutated WORKING TREE src/client/view.cpp (VIOLATION, see below),
                  rebuilt rtsc_view_tests, observed RED, restored from view.cpp.e2bak,
                  forced mtime touch, rebuilt, observed GREEN.
  status        : conclusion valid, METHOD was a write-domain violation.

### E2-C3  contract item 14 name missing
  evidence      : git grep finds no `fit_downscale_uses_area_and_1to1_uses_exact`
  function covered by test_view.cpp:646-677 view_choose_resample_covers_every_axis_combination
  verdict       : functional coverage YES, contract traceability NO -> must rename/add

## Violations on record
V1 mutated src/client/view.cpp and src/ui/window_win32.cpp in the working tree
V2 Copy-Item mtime preservation hid a missed rebuild, producing a wrong public claim

## Corrections in force
C1 mutations only in evidence/batch942-audit-b/mut/ copies
C2 after any restore: git grep for the mutation signature + force touch + green run
C3 every conclusion names its evidence file, its exe/lib mtime, and same-batch status
