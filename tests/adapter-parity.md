# Adapter migration index

The source ranges below use revision `fb89c4857a350f23aca0e0d9173ab22d592d30f9`. Each source stem names the former program and its corresponding Bash entry point. Blood functions are under `platform/host` unless a path is given. This is a source comparison. Execution belongs to the regression run.

| Platform source | Source lines and replacement |
| --- | --- |
| remote | 1–74 frames.blood components, common, delta, restore. 75–101 posix.blood private and opened, remote.blood keys and put_file. 102–146 posix.blood child, stop and write_all, frames.blood frame, send and packet. 147–176 channel and the server and browser poll loops. 177–206 command and clip. 207–270 server.blood Session, events and publish. 271–342 control, media and serve. 343–376 browser.blood present. 377–444 http and browser. 445–491 remote.blood connect and remote, remote.sh. |
| pty_term | 1–45 terminal.blood run_in_pty and spawn_pty, posix.blood stop. 46–66 pty_term.sh. |
| schedule | 1–36 schedule.blood Job and save_job. 37–52 read_job and start_desk. 53–97 schedule.sh and schedule.blood schedule, decision and job_lock. The caller opens the job directory on descriptor 8. |
| olo_daemon | 1–31 olo_daemon.sh default and agent.blood exchange. 32–101 serve_agent, line_from and cleanup_socket. 102–116 agent_send and olo_daemon.sh. |
| vc4_cache | 1–35 vc4_configure and terminal.blood cache. 36–40 vc4_cache.sh. |
| fonts/bake | 1–12 bake.sh digest checks. 13–25 fonts/bake.blood export_masks, bake and glyph. |

| Test source | Source lines and replacement |
| --- | --- |
| remote_test | 1–38 replay_checks.blood workspace, rect, block, reject_patch and replay_check. 39–60 remote_test.sh replay and clip fixtures. 61–96 protocol_check. 97–125 peer and link_check. 126–140 protocol_check delayed reader and ordering. 141–146 remote_test.sh deadline and optional link. |
| schedule_test | 1–23 schedule-crash and job_lock. 24–48 schedule_test.sh dispatch, arm, stalled process, sync fault and hard-link recovery. 49–67 duplicate, grant fields, time and revocation. 68–86 abrupt exit, torn record, all three malformed requests. |
| browser_test | 1–49 browser_test.sh page fixture and three retained Chrome API assertions. 50–77 session navigation, keyboard, calculation, stale click, stop and disconnect. 78–82 ChromeDriver setup and cleanup. |
| control_test | 1–24 desktop_io.sh initial_frames and control_test.sh. 25–48 ui.blood audit_node, ui, disabled update refusal. 49–76 keyboard, mouse, counts and both profiles. |
| view_test | 1–44 view_test.sh tree, ui.blood ui, shot, emit_view. 45–77 capture, all apps and photo refusal. 78–130 cached drag, clicks, stale and private fields, tab, activity and updates. 131–156 check_views. 157–180 gate invalid and clipped cases. 181–197 command dispatch. |
| session_test | 1–30 session_test.sh filtered and service, linux/brokers.blood. 31–87 expect, tray, mouse, tree. 88–138 initial children, tray and hidden graphs. 139–217 Tracker, note, reopen, cursor and undo. 218–274 stopped editor, drag, cancellation and calculator. 275–358 Terminal, palette, hidden bar, resize and workspace. 359–381 retained edit, conflict and recovery. 382–458 Clock through HexView. 459–500 Expander, Screenshot, Viewer and AgentScreens. 501–537 invalid media and optional PCM suspension. 538–591 Activity links, final tools, 19 broker descriptors, file modes and shutdown. |
| media_test | 1–46 media_checks.blood packed, sound, invoke, blocked_error and hd_drawing. 47–111 connection and handed_off. 112–163 screen_pair, live and posix.blood exact. 164–201 workstation. 202–242 duplex and duplicate metadata. 243–288 variable_audio and paced_audio. 289–312 media_test.sh identity, media_test and no_tcp. 313–341 mux_check, local_checks, planes, edge and negotiation. 342–363 workstation modes, live sources and present_check. |
| game_test | 1–53 game_test.sh and linux/surfaces.blood launch, transfer, game, focus, release and replay refusal. |
| presentation_test | 1–18 linux/surfaces.blood launch, linux/presentation.blood video_frame. 19–81 backpressure and stall variants. 82–145 presentation, ui.blood remote_label, pixels, timing and shutdown. 146–153 presentation_test.sh silent and optional audio cases. |
| olo_test | 1–29 olo_test.sh socket_session and agent_send partial client. 30–54 transcript, six clicks and takeover. 55–71 REPL refusals and fixtures.sh expect_png. |
| platform_test adapter dependencies | 1–48 agent-exchange, terminal.blood pty_check and refuse_pty. 139–164 vc4_configure and cache. |
