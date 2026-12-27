"""Disposable-copy negative controls for rboxb-desktop B0+B1 (pattern R2)."""
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import shutil, subprocess as sp, sys, tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import build

# (scope, filename, old_text, new_text, expected_case_id)
# The default run includes the pinned stream and session packages.
# --stream and --session isolate one group for local iteration.
STREAM_MUTATIONS = [
    ("MIX", "mixer.blood", "next<=4294967295-frames", "next<4294967295-frames", 5),
    ("MEDIA", "media.blood", "len==8+w*h*4", "len==7+w*h*4", 4),
    ("MEDIA", "media.blood", "next+n>4294967295", "next+n>4294967296", 5),
    ("MIX", "mixer.blood", "if v< -32768", "if v< -32768 && v> -65536", 3),
    ("MIX", "mixer.blood", "if net { NET_EVENT }", "if due { AUDIO_EVENT } else if net { NET_EVENT }", 4),
    ("STREAM", "channel.blood", "WINDOW:u32=268435456", "WINDOW:u32=33200000", 1),
    ("STREAM", "scanlines.blood", "values[x]=row[i]^old[i]", "values[x]=row[i]^old[i]^1", 13),
    ("STREAM", "scanlines.blood", "prediction(left,above,nw).to_u32()", "prediction(left,above,nw).to_u32()+1", 10),
    ("STREAM", "edge.blood", "if a*b<=0", "if a*b==0", 5),
]
PLAYER_MUTATIONS = [
    ("PLAYER", "player.blood", "(head+offset)%4", "(head+offset)%3", 2),
    ("PLAYER", "player.blood", "pts[player_slot(head,1)]<=heard", "pts[player_slot(head,1)]<heard", 3),
    ("LETTERBOX", "pi_present.blood", "h*WIDTH/w }", "h*WIDTH/(w+1) }", 2),
    ("LETTERBOX", "pi_present.blood", "if dh==0 { dh=1 }", "if dh==0 { dh=0 }", 1),
]
SESSION_MUTATIONS = [
    ("SESSION", "session.blood", "on_desk(m,win) && !win.rolled", "on_desk(m,win)", 1591),
    ("SESSION", "session.blood", "PANEL_ACTIVITY,PANEL_PREFS,PANEL_MEDIA", "PANEL_ACTIVITY,PANEL_TASKS,PANEL_MEDIA", 1596),
    ("TASKS", "observations.blood", "word64(out,2)>=253402300800", "word64(out,2)>=1", 4),
    ("SESSION", "documents.blood", "if rows>35 { 35u64 }", "if rows>36 { 36u64 }", 1428),
]
MODEL_MUTATIONS = [
    ("VIEW", "view_main.blood", "n<=1048576", "n<1048576", 1),
    ("VIEW", "view_main.blood", "wav_rd_u16_le(data,12)==1280", "wav_rd_u16_le(data,12)>=1280", 3),
    ("OLOCMD", "olo_main.blood", "parse_screen(split_tok(line,1))==1", "parse_screen(split_tok(line,1))<=1", 1),
    ("OLOCMD", "olo_main.blood", "srv.screens[s] = saved; break", "break", 3),
    ("DRAWING", "drawing.blood", "used<=VIEW_LIMIT-36-n", "used<VIEW_LIMIT-36-n", 1),
    ("REPLAY", "replay.blood", "std.i64.MAX/span", "std.i64.MAX", 19),
    ("REPLAY", "replay.blood", "budget-=cost", "budget+=cost", 20),
    ("REPLAY", "replay.blood", "desktop && count<27", "desktop && count<=27", 21),
    ("FONT", "font.blood", "rows<=len/stride", "rows<len/stride", 502),
    ("PERF", "perf_rt.blood", "if left==right { 0 }", "if left==right { 1 }", 901),
    ("PERF", "perf_rt.blood", "if x< -1073741823", "if x<= -1073741823", 20),
    ("PERF", "perf_rt.blood", "if inside { hits+=1 }", "if inside { hits+=2 }", 22),
    ("SHARE", "share.blood", "bank=vacant", "bank=7", 10),
    ("DDYN", "deflate_dyn.blood", "take = (lim - oc) * 2", "take = lim - oc", None),
    ("HINTS", "mldsa.blood", "if bs[off + p] != 0", "if bs[off + p] > 1", 3),
    ("KEMENC", "pqc_wire.blood", "if a >= KEM_Q || b >= KEM_Q", "if a > KEM_Q || b >= KEM_Q", 2),
    ("PQC", "pqc.blood", "block[rem]=ds", "block[rem]=ds^1", 3),
    ("PQC", "pqc.blood", "kem_butterflies(mut a,start+len,len/2,zetas[2*k+1])",
     "kem_butterflies(mut a,start+len,len/2,zetas[2*k])", 10),
    ("PQC", "pqc.blood", "dsa_butterflies(mut a,start+len,len/2,zetas[2*k+1])",
     "dsa_butterflies(mut a,start+len,len/2,zetas[2*k])", 100),
    ("WIRE", "wire.blood", "r.head = RING_MASK",
     "r.head = RING_MASK-1", 212),
    ("DMN", "daemon_core.blood", "b.children[i].tripped_at_ms = newest",
     "b.children[i].tripped_at_ms = now_ms", 31),
    ("AUDIO", "audio.blood", "r.ratio_q16>=left",
     "r.ratio_q16>left", 31),
    ("SCENE", "scene.blood", "arena.nodes[i-1].depth.to_u64()+1",
     "arena.nodes[i-1].depth.to_u64()+2", 3),
    ("REPLAY", "replay.blood", "r.x1==c.x1 && r.y1==c.y1", "r.y1==c.y1", 2),
    ("REPLAY", "replay.blood", "1048576u32", "393216u32", 17),
    ("THEME", "theme.blood", "v * 2 > SRGB_LIN_U24[lo]", "v * 2 >= SRGB_LIN_U24[lo]", 2000),
    ("THEME", "theme.blood", "let b = 3 * y * (y + 1) + 1",
     "let b = 3 * y * (y + 1) + 2", 2),
    ("THEME", "theme.blood",
     "let hi = if ya >= yb { ya } else { yb }\n    let lo = if ya >= yb { yb } else { ya }\n    (hi + LUM_OFFSET_U38) * 100 >=",
     "let hi = ya\n    let lo = yb\n    (hi + LUM_OFFSET_U38) * 100 >=", None),
    ("REGION", "region.blood", "out.bands[out.band_len - 1].y2 = y2\n                return",
     "out.bands[out.band_len - 1].y2 = y2", None),
    ("REGION", "region.blood", "if len > 0 && row[len - 1].x2 >= x1 {",
     "if len > 0 && row[len - 1].x2 > x1 {", None),
    ("LAYOUT", "layout.blood", "if r < 0 { q - 1 } else { q }",
     "q", None),
    ("LAYOUT", "layout.blood", "let rounded = if num >= 0 { (num + 2) / 4 } else { (num - 2) / 4 }",
     "let rounded = num / 5", None),
    ("LAYOUT", "layout.blood", "let x = (if rx < wx { wx } else if rx > max_x { max_x } else { rx }).to_i32()",
     "let x = (if rx < wx { wx } else { rx }).to_i32()", None),
    ("SCENE", "scene.blood", "if count > 1 { return SelectOutcome { status: SEL_AMBIGUOUS, index: 0, matches: count } }",
     "if count > 2 { return SelectOutcome { status: SEL_AMBIGUOUS, index: 0, matches: count } }", 600),
    ("SCENE", "scene.blood", "i += step",
     "i += step + 1", None),
    ("SCENE", "scene.blood", "else if region_eq(vis, t_reg) { OCC_VISIBLE }",
     "else if true { OCC_VISIBLE }", 611),
    ("FONT", "font.blood", "if op >= res + one {",
     "if op > res + one {", None),
    ("FONT", "font.blood", "let da = b.to_i32() - c.to_i32()",
     "let da = b.to_i32() + c.to_i32()", None),
    ("FONT", "font.blood", "reflected_table(0xedb88320)",
     "reflected_table(0xedb88321)", 500),
    ("RASTER", "raster.blood", "(x + (x >> 8)) >> 8",
     "(x + (x >> 7)) >> 8", None),
    ("RASTER", "raster.blood", "if neg { -val } else { val }",
     "val", 70101),
    ("RASTER", "raster.blood", "let b_scale = 256 - (w * 72) / 100",
     "let b_scale = 256", 70401),
    ("WIRE", "wire.blood", "if r.head - r.tail >= RING_CAP { return WIRE_ERR_FULL }",
     "if r.head - r.tail > RING_CAP { return WIRE_ERR_FULL }", 10),
    ("WIRE", "wire.blood", "if actor != CTRL_HUMAN && s.controller == CTRL_HUMAN { return WIRE_ERR_HUMAN_CTRL }",
     "if false { return WIRE_ERR_HUMAN_CTRL }", 310),
    ("WIRE", "wire.blood", "s.credits -= 1",
     "s.credits = s.credits", 320),
    ("DISPLAY", "display.blood", "srv.screens[screen_id].px = (n.rect.x1.to_i32() + n.rect.x2.to_i32()) / 2",
     "srv.screens[0].px = (n.rect.x1.to_i32() + n.rect.x2.to_i32()) / 2", 50),
    ("DISPLAY", "display.blood", "else { c.acc = c.acc + c.entry }",
     "else { c.acc = c.acc - c.entry }", 44),
    ("DISPLAY", "display.blood", "e.mean_us + 2 * e.var_us + 500",
     "0", 70),
    ("DESKCALC", "deskcalc.blood", "if b == 0 { return a << shift }",
     "if b == 0 { return a }", None),
    ("DESKCALC", "deskcalc.blood", "let rhs = pratt_parse(src, mut p, lbp + 1)",
     "let rhs = pratt_parse(src, mut p, lbp)", 1103),
    ("DESKCALC", "deskcalc.blood", "let neg = (num < 0) != (den < 0)",
     "let neg = false", 1104),
    ("VT500", "vt500.blood", "if b == 0x1b { v.state = ST_ESCAPE; vt_reset_params(mut v); return }",
     "if b == 0x1b && v.state == ST_GROUND { v.state = ST_ESCAPE; vt_reset_params(mut v); return }", None),
    ("VT500", "vt500.blood", "if p == 0 { v.fg = 7; v.bg = 0; i += 1 }",
     "if p == 0 { v.fg = 1; v.bg = 0; i += 1 }", 12001),
    ("QUERY", "query.blood", "(doc_bloom & needle_bloom) == needle_bloom",
     "(doc_bloom & needle_bloom) == doc_bloom", None),
    ("QUERY", "query.blood", "if needle.len > hay.len { return false }",
     "if needle.len > hay.len { return true }", 401),
    ("DESK", "desk.blood", "if actor == CTRL_AGENT && d.credit.controller == CTRL_HUMAN { return OLO_ERR_HUMAN_CTRL }",
     "if false { return OLO_ERR_HUMAN_CTRL }", 60),
    ("DESK", "desk.blood", "while m != 0 { c += m & 1; m = m >> 1 }",
     "while m != 0 { c += 2; m = m >> 1 }", 20),
    ("VECTOR", "vector.blood", "if alpha[8 * VEC_DIM + 8] != 255 { return 2 }",
     "if alpha[8 * VEC_DIM + 8] != 0 { return 2 }", 2),
    ("AUTH", "auth.blood", "block[rem] = block[rem] ^ 0x06",
     "block[rem] = block[rem] ^ 0x01", 1),
    ("AUTH", "auth.blood", "if (perms & t.perm_mask) != perms { return AUTH_ERR_WIDEN }",
     "if false { return AUTH_ERR_WIDEN }", 17),
    ("AUTH", "auth.blood", "if !digest_eq(expected, t.mac) { return AUTH_ERR_BAD_MAC }",
     "if false { return AUTH_ERR_BAD_MAC }", 18),
    ("SHARE", "share.blood", "phase = if srv.inject_sync_fail { PHASE_SYNC_FAILED } else { PHASE_COMMITTED }",
     "phase = PHASE_COMMITTED", 3),
    ("PQC", "pqc.blood", "const KEM_INV_128: u64 = 3303",
     "const KEM_INV_128: u64 = 3302", 10),
    ("PQC", "pqc.blood", "const DSA_INV_256: u64 = 8347681",
     "const DSA_INV_256: u64 = 8347680", 100),
    ("PQC", "pqc.blood", "let r0_centered = if rem > half { rem.to_i64() - DSA_TWO_POW_D.to_i64() } else { rem.to_i64() }",
     "let r0_centered = rem.to_i64() + 1", 120),
    ("LINUX", "linux_abi.blood", "if SECCOMP_ALLOW_LIST[i] == syscall_nr { return SECCOMP_RET_ALLOW }\n    }\n    SECCOMP_RET_KILL_PROCESS\n}",
     "if SECCOMP_ALLOW_LIST[i] == syscall_nr { return SECCOMP_RET_ALLOW }\n    }\n    SECCOMP_RET_ALLOW\n}", 10),
    ("LINUX", "linux_abi.blood", "st.console_evdev += 1",
     "st.agent_evdev += 1", 32),
    ("PMA", "pma.blood", "if two_way_find(hays[0], b\"abab\") != naive_find(hays[0], b\"abab\") { return 100 }",
     "if two_way_find(hays[0], b\"abab\") == naive_find(hays[0], b\"abab\") { return 100 }", 100),
    ("PMA", "pma.blood", "let run = m_prev[j - 1] + 4",
     "let run = m_prev[j - 1]", 203),
    ("KIT", "kit.blood", "if !is_utf8_cont(ch) { break }",
     "break", 3),
    ("KIT", "kit.blood", "if (w.active_mask & (1u64 << w.cur.to_u64())) == 0 { return 0 }",
     "if true { return 0 }", 45),
    ("TILE", "tile.blood", "CSR_NTILES * CSR_MAX_PRIMS",
     "128", 7),
    ("ATLAS", "atlas.blood", "a.hand=(a.hand+1)%RH_CAP\n        let keep0",
     "a.hand=0\n        let keep0", 12),
    ("HVIF", "hvif.blood", "if hvif_decode_16(bad).valid { return 5 }",
     "if !hvif_decode_16(bad).valid { return 5 }", 5),
    ("EXTRAS", "extras.blood", "if palette_top_app(b\"dc\") != 1 { return 30 }",
     "if palette_top_app(b\"dc\") == 1 { return 30 }", 30),
    ("LIVE", "live.blood", "if l.focused_win_id != l.wm_edit.id || !wm_is_visible(l.wm_edit) { return }",
     "if !wm_is_visible(l.wm_edit) { return }", 10),
    ("LIVE", "live.blood", "if bins.total != 29 || bins.overflow { return 1 }",
     "if bins.total != 0 || bins.overflow { return 1 }", 1),
    ("AUDIO", "audio.blood", "if last_dec >= 0 { return 10 }",
     "if last_dec <= 0 { return 10 }", 10),
    ("COMP", "compositor.blood", "(expected.hi != 0 || expected.lo != 0) && cap_eq(expected, presented)",
     "cap_eq(expected, presented)", 3),
    ("COMP", "compositor.blood", "if hot_unplug_rescue(mut wins, 3, 1) != 2 { return 21 }",
     "if hot_unplug_rescue(mut wins, 3, 1) != 0 { return 21 }", 21),
    ("APPS2", "apps2.blood", "if lcs_len(b\"ABCBDAB\", b\"BDCABA\") != 4 { return 7 }",
     "if lcs_len(b\"ABCBDAB\", b\"BDCABA\") != 0 { return 7 }", 7),
    ("BFS", "bfs_wal.blood", "if want_crc != got_crc { r.torn_tail = true; break }",
     "if false { r.torn_tail = true; break }", 14),
    ("BFS", "bfs_wal.blood", "if ch == 0 || ch == 47 || ch == 92 { return false }",
     "if ch == 0 { return false }", 2),
    ("CODEC", "codec_ext.blood", "if adler32_combine(a1, a2, 6) != adler32(full) { return 1 }",
     "if adler32_combine(a1, a2, 6) == adler32(full) { return 1 }", 1),
    ("LIVE24", "live24.blood", "if doctor_health_score(29, 29) != 100 { return 2 }",
     "if doctor_health_score(29, 29) == 100 { return 2 }", 2),
    ("DEEP", "deep.blood", "if sntp_parse_unix_utc(resp) != 1798091400 { return 41 }",
     "if sntp_parse_unix_utc(resp) == 1798091400 { return 41 }", 41),
    ("DEEP", "deep.blood", "if dc.head0_flips != f0_pre || dc.head1_flips <= f1_pre { return 50 }",
     "if dc.head0_flips == f0_pre { return 50 }", 50),
    ("KITX", "kit_ext.blood", "if pos>pt_len(pt) { return false }",
     "if pos>pt_len(pt)+1 { return false }", 16),
    ("KITX", "kit_ext.blood", "if compute_scrollbar_thumb_offset(150, 50, 100) != 75 { return 22 }",
     "if compute_scrollbar_thumb_offset(150, 50, 100) == 75 { return 22 }", 22),
    ("QRYX", "query_ext.blood", "if intersect_sorted_u64(a, b, mut res) != 2 || res[0] != 3 || res[1] != 5 { return 10 }",
     "if intersect_sorted_u64(a, b, mut res) == 2 { return 10 }", 10),
    ("QRYX", "query_ext.blood", "if !lex_lt_16(k1, k2) || !lex_lt_16(k2, k3) { return 20 }",
     "if lex_lt_16(k1, k2) { return 20 }", 20),
    ("GFXX", "gfx_ext.blood", "if region_area_i64(f2) != 500 { return 2 }",
     "if region_area_i64(f2) == 500 { return 2 }", 2),
    ("GFXX", "gfx_ext.blood", "if (bw.buf.view_of()[0] & 7) != 5 { return 40 }",
     "if (bw.buf.view_of()[0] & 7) == 5 { return 40 }", 40),
    ("GPOS", "font_gpos.blood", "if gpos_kern_x_adv(tbl, 36, 57) != -80 { return 1 }",
     "if gpos_kern_x_adv(tbl, 36, 57) == -80 { return 1 }", 1),
    ("GPOS", "font_gpos.blood", "let end=st_off+16+c1_cnt*c2_cnt*(s1+s2)",
     "let end=st_off+16+c1_cnt*c2_cnt*s1", 12),
    ("DDYN", "deflate_dyn.blood", "bw.buf.push_byte((a & 255).to_u8())",
     "bw.buf.push_byte((a & 254).to_u8())", 13),
    ("DDYN", "deflate_dyn.blood", "if !huff_kraft_ok(ls, 7) { return 1 }",
     "if huff_kraft_ok(ls, 7) { return 1 }", 1),
    ("DMN", "daemon_core.blood", "if dmn_attach_shm(mut b, c1, 10, 640, 400, false) != DMN_ERR_UNSEALED { return 2 }",
     "if dmn_attach_shm(mut b, c1, 10, 640, 400, false) == DMN_ERR_UNSEALED { return 2 }", 2),
    ("DMN", "daemon_core.blood", "if dmn_commit_frame(mut b, c2, 10, mut w) != DMN_ERR_DENIED { return 5 }",
     "if dmn_commit_frame(mut b, c2, 10, mut w) == DMN_ERR_DENIED { return 5 }", 5),
    ("AAFN", "aa_font.blood", "if aa_kern_px(65, 86, 14) >= 0 { return 2 }",
     "if aa_kern_px(65, 86, 14) < 0 { return 2 }", 2),
    ("UIIC", "ui_theme_icons.blood", "if !meets_contrast(t.ink, t.panel, CONTRAST_AA_TEXT_X100) { return 1 + id.to_u64() }",
     "if meets_contrast(t.ink, t.panel, CONTRAST_AA_TEXT_X100) { return 1 + id.to_u64() }", 1),
    ("UIDS", "ui_desktop.blood", "if c0.y1 != 30 || c9.y1 != 33 { return 1 }",
     "if c0.y1 == 30 || c9.y1 == 33 { return 1 }", 1),
    ("AUTH", "auth.blood", "if t.perm_mask != eff_perm || t.screen_mask != eff_screen || t.expires_at != eff_exp || t.prefix_len != eff_plen {",
     "if false {", 20),
    ("AUTH", "auth.blood", "pre.len == path.len || path[pre.len] == 47 || pre[pre.len-1] == 47",
     "true", 39),
    ("UIIC", "ui_theme_icons.blood", "if !meets_contrast(t.accent_fg, t.accent, CONTRAST_AA_TEXT_X100) { return 50 + id.to_u64() }",
     "if meets_contrast(t.accent_fg, t.accent, CONTRAST_AA_TEXT_X100) { return 50 + id.to_u64() }", 50),
    ("DMN", "daemon_core.blood", "kn >= b.children[i].max_restarts.to_u64()",
     "kn > b.children[i].max_restarts.to_u64()", 11),
    ("AUDIO", "audio.blood", "if fvu < 40 || fbands[0] > 10 { return 19 }",
     "if fvu >= 40 && fbands[0] <= 10 { return 19 }", 19),
    ("KITX", "kit_ext.blood", "if !pt_undo(mut pt) || pt_len(pt) != 12 { return 6 }",
     "if pt_undo(mut pt) && pt_len(pt) == 12 { return 6 }", 6),
    ("BFS", "bfs_wal.blood", "if !wal_v2_replay(v2.view_of()).torn_tail { return 43 }",
     "if wal_v2_replay(v2.view_of()).torn_tail { return 43 }", 43),
    ("LINUX", "linux_abi.blood", "if seccomp_tier_decide(SANDBOX_SHELL_HOST, SYS_IO_URING_SETUP) != SECCOMP_RET_KILL_PROCESS { return 44 }",
     "if seccomp_tier_decide(SANDBOX_SHELL_HOST, SYS_IO_URING_SETUP) == SECCOMP_RET_KILL_PROCESS { return 44 }", 44),
    ("UIIC", "ui_theme_icons.blood", "if !meets_contrast(t.accent_fg, t.accent_bot, CONTRAST_AA_TEXT_X100) { return 110 + id.to_u64() }",
     "if meets_contrast(t.accent_fg, t.accent_bot, CONTRAST_AA_TEXT_X100) { return 110 + id.to_u64() }", 110),
    ("DMN", "daemon_core.blood", "if dmn_child_crashed_at(mut b, 9, 90000) { return 20 }",
     "if !dmn_child_crashed_at(mut b, 9, 90000) { return 20 }", 20),
    ("DMN", "daemon_core.blood", "now_ms < ts || now_ms - ts < 60000",
     "now_ms >= ts && now_ms - ts < 60000", 23),
    ("LINUX", "linux_abi.blood", "if seccomp_tier_decide_ex(SANDBOX_READONLY_FS, AUDIT_ARCH_X86_64, SYS_OPENAT, OPENAT_WRITE_MASK) != SECCOMP_RET_KILL_PROCESS { return 47 }",
     "if seccomp_tier_decide_ex(SANDBOX_READONLY_FS, AUDIT_ARCH_X86_64, SYS_OPENAT, OPENAT_WRITE_MASK) == SECCOMP_RET_KILL_PROCESS { return 47 }", 47),
    ("DEEP", "deep.blood", "if sntp_parse_unix_utc(kod) != 0 { return 43 }",
     "if sntp_parse_unix_utc(kod) == 0 { return 43 }", 43),
    ("BRTK", "beos_rt.blood", "rt.wins[win_id].commits = rt_add(rt.wins[win_id].commits,1)",
     "rt.wins[win_id].commits = rt_add(rt.wins[win_id].commits,0)", 4),
    ("SBOX", "sandbox_rt.blood", "if !child.no_new_privs || child.tier > parent.tier { return false }",
     "if false { return false }", 2),
    ("OLOL", "olo_live.blood", "node_actionable(b.apps[i].node_flags[k])",
     "(b.apps[i].node_flags[k] & FLAG_ENABLED) != 0", 19),
    ("SBOX", "sandbox_rt.blood", "if now_ns >= s.deadline_ns", "if now_ns > s.deadline_ns", 23),
    ("OLOL", "olo_live.blood", "if is_xy_human && !socket_op_allowed(sock_class, peer_uid, console_uid, true) {",
     "if false {", 7),
    ("ENTP", "enterprise_rt.blood", "if usb_eval_policy(mut pol, 0xfeed, 0xbad0, USB_CLASS_HID) != USB_VERDICT_DENY { return 4 }",
     "if usb_eval_policy(mut pol, 0xfeed, 0xbad0, USB_CLASS_HID) == USB_VERDICT_DENY { return 4 }", 4),
    ("PERF", "perf_rt.blood", "val <= f.signaled || val > f.submitted",
     "val <= f.signaled", 6),
    ("BRTK", "beos_rt.blood", "&& !w.stalled && !w.owner_locked", "&& !w.owner_locked", 7),
    ("BRTK", "beos_rt.blood", "(r.tail + r.count) & RT_INPUT_MASK", "r.count & RT_INPUT_MASK", 19),
    ("BRTK", "beos_rt.blood", "let e2 = dll_add(d.e2_ns,dll_gain(e,d.gain_c_q10))",
     "let e2 = d.e2_ns", 14),
    ("SBOX", "sandbox_rt.blood", "if openat2_flags_safe(RESOLVE_BENEATH) { return 15 }",
     "if !openat2_flags_safe(RESOLVE_BENEATH) { return 15 }", 15),
    ("OLOL", "olo_live.blood", "if olo_live_drive_epoch(b2, SOCK_CLASS_AGENT, 1000, 1000, 300, ROLE_BUTTON, 1, false, 1) != OLO_ERR_STALE_EPOCH { return 14 }",
     "if olo_live_drive_epoch(b2, SOCK_CLASS_AGENT, 1000, 1000, 300, ROLE_BUTTON, 1, false, 1) == OLO_ERR_STALE_EPOCH { return 14 }", 14),
    ("ENTP", "enterprise_rt.blood", "rev_is_revoked(revoked, g.grant_id, g.revision)", "false", 37),
    ("ENTP", "enterprise_rt.blood", "if p.composite_hid_storage { return USB_VERDICT_DENY }",
     "if false { return USB_VERDICT_DENY }", 19),
    ("PERF", "perf_rt.blood", "let bias0 = if is_top_left_edge(ax, ay, bx, by)",
     "let bias0 = if !is_top_left_edge(ax, ay, bx, by)", 18),
    ("BFS", "bfs_wal.blood", "if crc32c_castagnoli(b\"123456789\") != 0xe3069283u32 { return 44 }",
     "if crc32c_castagnoli(b\"123456789\") == 0xe3069283u32 { return 44 }", 44),
    ("BFS", "bfs_wal.blood", "if ra.valid_records != 1 || !ra.torn_tail { return 45 }",
     "if ra.valid_records == 1 && ra.torn_tail { return 45 }", 45),
    ("DMN", "daemon_core.blood", "if b.children[i].half_open {", "if false {", 28),
    ("PERF", "perf_rt.blood", "by > ay || (by == ay && bx < ax)", "by > ay || (by == ay && bx > ax)", 900),
    ("SBOX", "sandbox_rt.blood", "if w.counts[bucket] == 65535", "if w.counts[bucket] == 65534", 900),
    ("ENTP", "enterprise_rt.blood", "(c.sender!=0 && c.sender!=sender_id)", "false", 901),
    ("BFS", "bfs_wal.blood", "if !in_txn { r.torn_tail = true; break }", "if !in_txn { continue }", 46),
    ("DMN", "daemon_core.blood", "now_ms - b.children[i].tripped_at_ms < cooldown_ms",
     "now_ms - b.children[i].tripped_at_ms <= cooldown_ms", 30),
    ("AUDIO", "audio.blood", "if z_max == 0 || z_max > 32767 { return 21 }",
     "if z_max > 0 && z_max <= 32767 { return 21 }", 21),
    ("AUDIO", "audio.blood", "if co_r < 16200 || co_r > 16500 { return 24 }",
     "if co_r >= 16200 && co_r <= 16500 { return 24 }", 24),
    ("REGION", "region.blood", "let reg = region_collapse_overflow(input)", "let reg = input", 508),
    ("DESKCALC", "deskcalc.blood", "while den != 0 {", "for _: u64 in 0..32 { if den == 0 { break }", 1114),
    ("REGION", "region.blood", "if reg.overflow { region_from_rect(reg.extents) } else { reg }",
     "reg", 503),
    ("LAYOUT", "layout.blood", "out[i] = hi; frozen[i] = true; froze_any = true",
     "out[i] = hi; frozen[i] = true; froze_any = false", 831),
    ("VT500", "vt500.blood", "if b0 == 0xed && (b1 < 0x80 || b1 > 0x9f) { return false } // surrogate!",
     "if false { return false }", 12007),
    ("GPOS", "font_gpos.blood", "if end_g < start_g { return -1 } // reject malformed inverted range!",
     "if false { return -1 }", 21),
    ("AUTH", "auth.blood", "if path[j] == 0 || path[j] == 92 { return true }",
     "if false { return true }", 32),
    ("SHARE", "share.blood", "if sl.active && sl.subject_id == tok.subject_id && sl.req_id == req_id {",
     "if false {", 8),
    ("RASTER", "raster.blood", "if sep != analytic_box_shadow_mask(rect_new(4, 4, 12, 12), 8, 8, 8) { return 70412 }",
     "if sep == analytic_box_shadow_mask(rect_new(4, 4, 12, 12), 8, 8, 8) { return 70412 }", 70412),
    ("DESKCALC", "deskcalc.blood", "if !rat_eq(rat_approx_cf(Rational { num: 355, den: 113, err: 0 }, 10), 22, 7) { return 1113 }",
     "if rat_eq(rat_approx_cf(Rational { num: 355, den: 113, err: 0 }, 10), 22, 7) { return 1113 }", 1113),
    ("VECTOR", "vector.blood", "if ca_out[8 * VEC_DIM + 8] != 255 || ca_out[0] != 0 || ca_out[255] != 0 { return 44 }",
     "if ca_out[8 * VEC_DIM + 8] == 255 { return 44 }", 44),
    ("KIT", "kit.blood", "if w2.state != WIN_NORMAL || w2.x != 30 || w2.y != 40 || w2.w != 200 || w2.h != 120 { return 71 }",
     "if w2.state == WIN_NORMAL { return 71 }", 71),
    ("KIT", "kit.blood", "if w2.w != w2.min_w || w2.x + w2.w != anchor_r { return 72 }",
     "if w2.w == w2.min_w { return 72 }", 72),
    ("KIT", "kit.blood", "if wm_check_dblclick(mut dc, 1, 90, 90, 1200) { return 78 } // clock rollback rejected!",
     "if !wm_check_dblclick(mut dc, 1, 90, 90, 1200) { return 78 }", 78),
    ("KIT", "kit.blood", "if hw.state != WIN_MAXIMIZED || hw.x != 0 || hw.y != 22 || hw.w != 640 || hw.h != 378 { return 82 }",
     "if hw.state == WIN_MAXIMIZED { return 82 }", 82),
]

def platform_case(pkg,scope):
    # Re-run the same guard in the disposable package after both compile
    # stages rejected it. Leave all other obligations and imports intact.
    source={"MEDIA":"media","MIX":"mixer","STREAM":"scanlines","PLAYER":"player","LETTERBOX":"pi_present"}[scope]
    model=pkg/(source+".blood")
    call=scope.lower()+"_counterexample()"
    anchor="("+call+")"
    text=model.read_text()
    assert text.count(anchor)==1
    model.write_text(text.replace(anchor,"(0)"))
    entry=pkg/("player.blood" if scope in {"PLAYER","LETTERBOX"} else "stream.blood")
    entry.write_text(entry.read_text().split("pub fn main()")[0]+"""
pub fn main()->u8 needs { std.sys.Stdio } {
    let b=std.bytes.Bytes.new()
    b.push_u64("""+call+""")
    try { std.sys.Stdio.write_out(b.view_of())?;0 } catch { _=>1 }
}
""")
    build.blood(pkg,"build","--release","--opt","z","-o","witness")
    return int(sp.check_output([pkg/"witness"],timeout=10))

def check_mutation(scope: str, fname: str, old: str, new: str, expected_id, prepared=None):
    with tempfile.TemporaryDirectory(prefix="rbd-neg-") as d:
        pkg = Path(d)
        if prepared is not None:
            shutil.copytree(prepared,pkg,dirs_exist_ok=True)
        elif scope in {"MEDIA","MIX","STREAM"}:
            import link
            link.prepare(pkg,"rbd-stream")
        elif scope in {"PLAYER","LETTERBOX"}:
            import present
            present.prepare_arm(pkg,"rbd-present-ipc")
        elif scope in {"SESSION", "TASKS"}:
            import session
            session.package(pkg)
        else:
            target={"REPLAY":"rbd-view", "VIEW":"rbd-view", "OLOCMD":"olo-screen",
                    "HINTS":"rbd-mldsa", "KEMENC":"rbd-pqc-wire"}.get(scope,"rbd-core")
            build.package(pkg,target)
        target = pkg / fname
        text = target.read_text()
        assert text.count(old) == 1, f"mutation anchor not unique in {fname}: {old!r}"
        target.write_text(text.replace(old, new, 1))
        for stage in ("check", "build"):
            args = [build.toolchain.compiler(), stage]
            if stage == "build":
                args.extend(["--release", "--opt", "z", "-o", "bad"])
            proc = sp.run(args, cwd=pkg, text=True, capture_output=True, timeout=build.COMPILE_TIMEOUT)
            msg = proc.stdout + proc.stderr
            assert proc.returncode != 0, f"{scope} mutation passed {stage}: {old!r}"
            assert "invalid_const_expression" in msg, f"{scope} unexpected error on {stage}: {msg}"
        actual = platform_case(pkg,scope) if scope in {"MEDIA","MIX","STREAM","PLAYER","LETTERBOX"} else build.replay(pkg,scope)
        if expected_id is not None:
            assert actual == expected_id, f"{scope} expected case {expected_id}, got {actual} for {old!r}"
        else:
            assert actual > 0, f"{scope} replayed 0 for {old!r}"
        return f"{scope} {fname} rejected check+build case {actual}"

def check_ffi_refusal():
    with tempfile.TemporaryDirectory(prefix="rbd-ffi-") as d:
        pkg = Path(d)
        build.package(pkg, "rbd-core")
        main = pkg / "main.blood"
        main.write_text(
            'namespace rbd\n'
            'extern service Bad { fn probe() -> i32 = "getuid" }\n'
            'pub fn main() -> u8 needs { std.sys.Stdio } {\n'
            '    provide { Bad } { let _ = Bad.probe(); 0 }\n'
            '}\n'
        )
        proc = sp.run([build.toolchain.compiler(), "check"], cwd=pkg, text=True, capture_output=True, timeout=build.COMPILE_TIMEOUT)
        msg = proc.stdout + proc.stderr
        assert proc.returncode != 0 and "service_wiring" in msg and ".Ffi" in msg, f"ffi refusal failed: {msg}"
        print("FFI main.blood rejected unauthorized extern service (missing .Ffi capability)")

def main():
    groups={"--stream":STREAM_MUTATIONS,"--session":SESSION_MUTATIONS,"--player":PLAYER_MUTATIONS}
    sys.path.insert(0,str(ROOT/"platform"))
    if sys.argv[1:2]==["--staged"] and len(sys.argv)==3:
        # Linux verifies the same packages the host supplied to blood test.
        with ThreadPoolExecutor(max_workers=2) as pool:
            runs=[pool.submit(check_mutation,*row,prepared=Path(sys.argv[2])/("gate-"+key[2:]))
                  for key,rows in groups.items() for row in rows]
            for run in runs: print(run.result())
        return
    if sys.argv[1:]:
        if len(sys.argv)!=2 or sys.argv[1] not in groups:
            raise SystemExit("usage: negative.py [--stream|--session|--player]")
        for row in groups[sys.argv[1]]: print(check_mutation(*row))
        return
    with ThreadPoolExecutor(max_workers=4) as pool:
        for result in pool.map(lambda row: check_mutation(*row), MODEL_MUTATIONS):
            print(result)
    for row in STREAM_MUTATIONS+SESSION_MUTATIONS+PLAYER_MUTATIONS:
        print(check_mutation(*row))
    check_ffi_refusal()
    count=len(MODEL_MUTATIONS)+len(STREAM_MUTATIONS)+len(SESSION_MUTATIONS)+len(PLAYER_MUTATIONS)
    print(f"Rejected {count+1} faulty builds ({count} mutations at check+build and one FFI refusal)")

if __name__ == "__main__":
    main()
