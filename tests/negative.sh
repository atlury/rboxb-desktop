#!/bin/bash
set -euo pipefail
umask 077
source "$(dirname "$0")/../platform/packages.sh"
select_compiler
work=
workers_init
trap 'trap "" HUP INT TERM; workers_cancel; if [[ $work ]]; then rm -rf -- "$work"; fi' EXIT
work=$(mktemp -d "${TMPDIR:-/tmp}/rbd-negative.XXXXXXXX")
stage=
count=0

check_failure() {
    local status=0
    bounded "$compile_time" "$compiler" "$@" >log 2>&1 || status=$?
    if ((status==124 || status>=128)); then
        cat log >&2
        fail_build "$scope $1 compiler timeout or signal (status=$status, limit=${compile_time}s)"
    fi
    if ((status==0)) || [[ -e bad ]] || ! grep -Fq invalid_const_expression log; then
        cat log >&2
        fail_build "Expected model refusal at $1 in $scope"
    fi
}
run_mutation() {
    local dir=$1
    shift
    local scope=$1 target=rbd-core gate=
    case $scope in
        MEDIA|MIX|STREAM) gate=stream ;;
        PLAYER|LETTERBOX) gate=player ;;
        SESSION|TASKS) gate=session ;;
        REPLAY|VIEW) target=rbd-view ;;
        OLOCMD) target=olo-screen ;;
        HINTS) target=rbd-mldsa ;;
        KEMENC) target=rbd-pqc-wire ;;
    esac
    if [[ $scope == MEDIA && ${6:-} == player ]]; then gate=player; fi
    mkdir "$dir"
    if [[ -n $stage ]]; then cp -R "$stage/gate-$gate/." "$dir/"
    else prepare_package "$dir" "${gate:-$target}"; fi
    replace_once "$dir/$2" "$3" "$4"
    (
        cd "$dir"
        check_failure check
        check_failure build --release --opt z -o bad
        actual=$(replay_guard "$scope")
        [[ $actual =~ ^[1-9][0-9]*$ && ( $5 == - || $actual == "$5" ) ]] || fail_build "$scope expected $5, got $actual"
        echo "$scope $2 rejected check+build case $actual"
    )
    rm -rf -- "$dir"
}

# Keep at most three private compilations in flight. Publish witness
# reports in request order, even when the compiler finishes out of order.
reported=0
flush_mutations() {
    workers_wait
    while ((reported<count)); do
        reported=$((reported+1))
        cat "$work/$reported.log"
    done
}
mutate() {
    count=$((count+1))
    worker_start "$work" run_mutation "$work/pkg.$count" "$@" >"$work/$count.log"
    if ((count-reported==3)); then flush_mutations; fi
}
ffi_refusal() (
    mkdir "$work/ffi"
    desktop_package "$work/ffi" rbd-core
    cd "$work/ffi"
    cat >main.blood <<'BLOOD'
namespace rbd
extern service Bad { fn probe() -> i32 = "getuid" }
pub fn main() -> u8 needs { std.sys.Stdio } {
    provide { Bad } { let _ = Bad.probe(); 0 }
}
BLOOD
    if bounded "$compile_time" "$compiler" check >log 2>&1 ||
        ! grep -Fq service_wiring log || ! grep -Fq .Ffi log; then
        cat log >&2
        fail_build 'Expected FFI refusal'
    fi
    echo 'FFI main.blood rejected unauthorized extern service (missing .Ffi capability)'
)
stream_cases() {
    mutate MIX mixer.blood 'next<=4294967295-frames' 'next<4294967295-frames' 5
    mutate MEDIA media.blood 'len==8+w*h*4' 'len==7+w*h*4' 4
    mutate MEDIA media.blood 'next+n>4294967295' 'next+n>4294967296' 5
    mutate MIX mixer.blood 'if v< -32768' 'if v< -32768 && v> -65536' 3
    mutate MIX mixer.blood 'if net { NET_EVENT }' 'if due { AUDIO_EVENT } else if net { NET_EVENT }' 4
    mutate STREAM channel.blood 'WINDOW:u32=268435456' 'WINDOW:u32=33200000' 1
    mutate STREAM scanlines.blood 'values[x]=row[i]^old[i]' 'values[x]=row[i]^old[i]^1' 13
    mutate STREAM scanlines.blood 'prediction(left,above,nw).to_u32()' 'prediction(left,above,nw).to_u32()+1' 10
    mutate STREAM edge.blood 'if a*b<=0' 'if a*b==0' 5
}
player_cases() {
    # The player shares the media model and has its own entry and other gates.
    mutate MEDIA media.blood 'len==8+w*h*4' 'len==7+w*h*4' 4 player
    mutate PLAYER player.blood '(head+offset)%4' '(head+offset)%3' 2
    mutate PLAYER player.blood 'pts[player_slot(head,1)]<=heard' 'pts[player_slot(head,1)]<heard' 3
    mutate LETTERBOX pi_present.blood 'h*WIDTH/w }' 'h*WIDTH/(w+1) }' 2
    mutate LETTERBOX pi_present.blood 'if dh==0 { dh=1 }' 'if dh==0 { dh=0 }' 1
}
session_cases() {
    mutate SESSION documents.blood 'document_printable(ch) && aa_char_adv(ch,size)>room' 'ch!=13 && aa_char_adv(ch,size)>room' 1426
    mutate SESSION documents.blood 'first-=gb_previous(g.buf[..first])' 'first-=1' 1435
    mutate SESSION session.blood 'on_desk(m,win) && !win.rolled' 'on_desk(m,win)' 1591
    mutate SESSION session.blood 'observe && !tray && !held' 'observe && !held' 4016
    mutate SESSION session.blood 'PANEL_ACTIVITY,PANEL_PREFS,PANEL_MEDIA' 'PANEL_ACTIVITY,PANEL_TASKS,PANEL_MEDIA' 1596
    mutate TASKS observations.blood 'word64(out,2)>=253402300800' 'word64(out,2)>=1' 4
    mutate SESSION documents.blood 'if rows>35 { 35u64 }' 'if rows>36 { 36u64 }' 1428
}
model_cases() {
    mutate KIT kit.blood 'c==0xed && w[1]>=0xa0' 'c==0xed && w[1]>0xa0' 11
    mutate KIT kit.blood 'c==0xf0 && w[1]<0x90' 'c==0xf0 && w[1]<0x80' 11
    mutate REGION region.blood 'pb = k' 'pb = k + 1' 510
    mutate AUDIO audio.blood '{ goal-1 } else { goal }' '{ goal } else { goal }' 25
    mutate CODEC codec_ext.blood 'blen > expected - raw.len()' 'blen >= expected - raw.len()' 3
    mutate VIEW view_main.blood 'n<=1048576' 'n<1048576' 1
    mutate VIEW view_main.blood 'wav_rd_u16_le(data,12)==1280' 'wav_rd_u16_le(data,12)>=1280' 3
    mutate OLOCMD olo_main.blood 'parse_screen(split_tok(line,1))==1' 'parse_screen(split_tok(line,1))<=1' 1
    mutate OLOCMD olo_main.blood 'srv.screens[s] = saved; break' break 3
    mutate DRAWING drawing.blood 'used<=VIEW_LIMIT-36-n' 'used<VIEW_LIMIT-36-n' 1
    mutate REPLAY replay.blood 'std.i64.MAX/span' std.i64.MAX 19
    mutate REPLAY replay.blood 'budget-=cost' 'budget+=cost' 20
    mutate REPLAY replay.blood 'desktop && count<27' 'desktop && count<=27' 21
    mutate FONT font.blood 'rows<=len/stride' 'rows<len/stride' 502
    mutate PERF perf_rt.blood 'if left==right { 0 }' 'if left==right { 1 }' 901
    mutate PERF perf_rt.blood 'if x< -1073741823' 'if x<= -1073741823' 20
    mutate PERF perf_rt.blood 'if inside { hits+=1 }' 'if inside { hits+=2 }' 22
    mutate SHARE share.blood 'rev_contains(srv.revoked_subjects,tok.subject_id)' 'false' 18
    mutate SHARE share.blood 'bank=vacant' 'bank=7' 10
    mutate SHARE share.blood 'sl.res.bytes == size' 'sl.res.bytes >= size' 11
    mutate SHARE share.blood 'return ShareResult {status:SHARE_FULL}' 'return ShareResult {status:AUTH_ERR_OP}' 14
    mutate DDYN deflate_dyn.blood 'take = (lim - oc) * 2' 'take = lim - oc' -
    mutate HINTS mldsa.blood 'if bs[off + p] != 0' 'if bs[off + p] > 1' 3
    mutate KEMENC pqc_wire.blood 'if a >= KEM_Q || b >= KEM_Q' 'if a > KEM_Q || b >= KEM_Q' 2
    mutate PQC pqc.blood 'block[rem]=ds' 'block[rem]=ds^1' 3
    mutate PQC pqc.blood 'kem_butterflies(mut a,start+len,len/2,zetas[2*k+1])' 'kem_butterflies(mut a,start+len,len/2,zetas[2*k])' 10
    mutate PQC pqc.blood 'dsa_butterflies(mut a,start+len,len/2,zetas[2*k+1])' 'dsa_butterflies(mut a,start+len,len/2,zetas[2*k])' 100
    mutate WIRE wire.blood 'r.head = RING_MASK' 'r.head = RING_MASK-1' 212
    mutate DMN daemon_core.blood 'b.children[i].tripped_at_ms = newest' 'b.children[i].tripped_at_ms = now_ms' 31
    mutate AUDIO audio.blood 'r.ratio_q16>=left' 'r.ratio_q16>left' 31
    mutate SCENE scene.blood 'arena.nodes[i-1].depth.to_u64()+1' 'arena.nodes[i-1].depth.to_u64()+2' 3
    mutate REPLAY replay.blood 'r.x1==c.x1 && r.y1==c.y1' 'r.y1==c.y1' 2
    mutate REPLAY replay.blood 1048576u32 393216u32 17
    mutate THEME theme.blood 'v * 2 > SRGB_LIN_U24[lo]' 'v * 2 >= SRGB_LIN_U24[lo]' 2000
    mutate THEME theme.blood 'let b = 3 * y * (y + 1) + 1' 'let b = 3 * y * (y + 1) + 2' 2
    mutate THEME theme.blood $'let hi = if ya >= yb { ya } else { yb }\n    let lo = if ya >= yb { yb } else { ya }\n    (hi + LUM_OFFSET_U38) * 100 >=' $'let hi = ya\n    let lo = yb\n    (hi + LUM_OFFSET_U38) * 100 >=' -
    mutate REGION region.blood $'out.bands[out.band_len - 1].y2 = y2\n                return' 'out.bands[out.band_len - 1].y2 = y2' -
    mutate REGION region.blood 'if len > 0 && row[len - 1].x2 >= x1 {' 'if len > 0 && row[len - 1].x2 > x1 {' -
    mutate LAYOUT layout.blood 'if r < 0 { q - 1 } else { q }' q -
    mutate LAYOUT layout.blood 'let rounded = if num >= 0 { (num + 2) / 4 } else { (num - 2) / 4 }' 'let rounded = num / 5' -
    mutate LAYOUT layout.blood 'let x = (if rx < wx { wx } else if rx > max_x { max_x } else { rx }).to_i32()' 'let x = (if rx < wx { wx } else { rx }).to_i32()' -
    mutate SCENE scene.blood 'if count > 1 { return SelectOutcome { status: SEL_AMBIGUOUS, index: 0, matches: count } }' 'if count > 2 { return SelectOutcome { status: SEL_AMBIGUOUS, index: 0, matches: count } }' 600
    mutate SCENE scene.blood 'i += step' 'i += step + 1' -
    mutate SCENE scene.blood 'else if region_eq(vis, t_reg) { OCC_VISIBLE }' 'else if true { OCC_VISIBLE }' 611
    mutate FONT font.blood 'if op >= res + one {' 'if op > res + one {' -
    mutate FONT font.blood 'let da = b.to_i32() - c.to_i32()' 'let da = b.to_i32() + c.to_i32()' -
    mutate FONT font.blood 'reflected_table(0xedb88320)' 'reflected_table(0xedb88321)' 500
    mutate RASTER raster.blood '(x + (x >> 8)) >> 8' '(x + (x >> 7)) >> 8' -
    mutate RASTER raster.blood 'if neg { -val } else { val }' val 70101
    mutate RASTER raster.blood 'let b_scale = 256 - (w * 72) / 100' 'let b_scale = 256' 70401
    mutate WIRE wire.blood 'if r.head - r.tail >= RING_CAP { return WIRE_ERR_FULL }' 'if r.head - r.tail > RING_CAP { return WIRE_ERR_FULL }' 10
    mutate WIRE wire.blood 'if actor != CTRL_HUMAN && s.controller == CTRL_HUMAN { return WIRE_ERR_HUMAN_CTRL }' 'if false { return WIRE_ERR_HUMAN_CTRL }' 310
    mutate WIRE wire.blood 's.credits -= 1' 's.credits = s.credits' 320
    mutate DISPLAY display.blood 'srv.screens[screen_id].px = (n.rect.x1.to_i32() + n.rect.x2.to_i32()) / 2' 'srv.screens[0].px = (n.rect.x1.to_i32() + n.rect.x2.to_i32()) / 2' 50
    mutate DISPLAY display.blood 'else { c.acc = c.acc + c.entry }' 'else { c.acc = c.acc - c.entry }' 44
    mutate DISPLAY display.blood 'e.mean_us + 2 * e.var_us + 500' 0 70
    mutate DESKCALC deskcalc.blood 'if b == 0 { return a << shift }' 'if b == 0 { return a }' -
    mutate DESKCALC deskcalc.blood 'let rhs = pratt_parse(src, mut p, lbp + 1)' 'let rhs = pratt_parse(src, mut p, lbp)' 1103
    mutate DESKCALC deskcalc.blood 'let neg = (num < 0) != (den < 0)' 'let neg = false' 1104
    mutate VT500 vt500.blood 'if b == 0x1b { v.state = ST_ESCAPE; vt_reset_params(mut v); return }' 'if b == 0x1b && v.state == ST_GROUND { v.state = ST_ESCAPE; vt_reset_params(mut v); return }' -
    mutate VT500 vt500.blood 'if p == 0 { v.fg = 7; v.bg = 0; i += 1 }' 'if p == 0 { v.fg = 1; v.bg = 0; i += 1 }' 12001
    mutate QUERY query.blood '(doc_bloom & needle_bloom) == needle_bloom' '(doc_bloom & needle_bloom) == doc_bloom' -
    mutate QUERY query.blood 'if needle.len > hay.len { return false }' 'if needle.len > hay.len { return true }' 401
    mutate DESK desk.blood 'if actor == CTRL_AGENT && d.credit.controller == CTRL_HUMAN { return OLO_ERR_HUMAN_CTRL }' 'if false { return OLO_ERR_HUMAN_CTRL }' 60
    mutate DESK desk.blood 'while m != 0 { c += m & 1; m = m >> 1 }' 'while m != 0 { c += 2; m = m >> 1 }' 20
    mutate VECTOR vector.blood 'if alpha > 255 { 255u8 }' 'if alpha > 255 { 254u8 }' 2
    mutate AUTH auth.blood 'block[rem] = block[rem] ^ 0x06' 'block[rem] = block[rem] ^ 0x01' 1
    mutate AUTH auth.blood 'if (perms & t.perm_mask) != perms { return AUTH_ERR_WIDEN }' 'if false { return AUTH_ERR_WIDEN }' 17
    mutate AUTH auth.blood 'if !digest_eq(expected, t.mac) { return AUTH_ERR_BAD_MAC }' 'if false { return AUTH_ERR_BAD_MAC }' 18
    mutate SHARE share.blood 'phase = if srv.inject_sync_fail { PHASE_SYNC_FAILED } else { PHASE_COMMITTED }' 'phase = PHASE_COMMITTED' 3
    mutate PQC pqc.blood 'const KEM_INV_128: u64 = 3303' 'const KEM_INV_128: u64 = 3302' 10
    mutate PQC pqc.blood 'const DSA_INV_256: u64 = 8347681' 'const DSA_INV_256: u64 = 8347680' 100
    mutate PQC pqc.blood 'let r0_centered = if rem > half { rem.to_i64() - DSA_TWO_POW_D.to_i64() } else { rem.to_i64() }' 'let r0_centered = rem.to_i64() + 1' 120
    mutate LINUX linux_abi.blood $'if SECCOMP_ALLOW_LIST[i] == syscall_nr { return SECCOMP_RET_ALLOW }\n    }\n    SECCOMP_RET_KILL_PROCESS\n}' $'if SECCOMP_ALLOW_LIST[i] == syscall_nr { return SECCOMP_RET_ALLOW }\n    }\n    SECCOMP_RET_ALLOW\n}' 10
    mutate LINUX linux_abi.blood 'st.console_evdev += 1' 'st.agent_evdev += 1' 32
    mutate PMA pma.blood 'if k <= mem { return j.to_i64() }' 'if k <= mem { return j.to_i64()+1 }' 100
    mutate PMA pma.blood 'let run = m_prev[j - 1] + 4' 'let run = m_prev[j - 1]' 203
    mutate KIT kit.blood 'if gb_width(w[i..])==w.len-i' 'if false' 3
    mutate KIT kit.blood 'if (w.active_mask & (1u64 << w.cur.to_u64())) == 0 { return 0 }' 'if true { return 0 }' 45
    mutate TILE tile.blood 'CSR_NTILES * CSR_MAX_PRIMS' 128 7
    mutate ATLAS atlas.blood $'a.hand=(a.hand+1)%RH_CAP\n        let keep0' $'a.hand=0\n        let keep0' 12
    mutate HVIF hvif.blood 'data[0] != 72 || data[1] != 86' 'data[1] != 86' 5
    mutate EXTRAS extras.blood 'best_s = s; best_i = i.to_u8()' 'best_s = s; best_i = 0' 30
    mutate LIVE live.blood 'if l.focused_win_id != l.wm_edit.id || !wm_is_visible(l.wm_edit) { return }' 'if !wm_is_visible(l.wm_edit) { return }' 10
    mutate LIVE tile.blood 'b.total = acc' 'b.total = acc+1' 1
    mutate AUDIO audio.blood 'let code = (code0 & 15).to_i32()' 'let code = (code0 & 7).to_i32()' 10
    mutate COMP compositor.blood '(expected.hi != 0 || expected.lo != 0) && cap_eq(expected, presented)' 'cap_eq(expected, presented)' 3
    mutate COMP compositor.blood 'if wins[i].head == dead_head' 'if wins[i].head != dead_head' 21
    mutate APPS2 apps2.blood 'cur[j] = prev[j - 1] + 1' 'cur[j] = prev[j - 1]' 7
    mutate BFS bfs_wal.blood 'if want_crc != got_crc { r.torn_tail = true; break }' 'if false { r.torn_tail = true; break }' 14
    mutate BFS bfs_wal.blood 'if ch == 0 || ch == 47 || ch == 92 { return false }' 'if ch == 0 { return false }' 2
    mutate CODEC codec_ext.blood 'let rem = len2 % ADLER_MOD' 'let rem = (len2+1) % ADLER_MOD' 1
    mutate LIVE24 apps2.blood '(ok_gates * 100) / total_gates' '(ok_gates * 99) / total_gates' 2
    mutate DEEP deep.blood 'ntp - SNTP_EPOCH_OFFSET }' 'ntp - SNTP_EPOCH_OFFSET + 1 }' 41
    mutate DEEP deep.blood 'dc.head1_flips += 1' 'dc.head0_flips += 1' 50
    mutate KITX kit_ext.blood 'if pos>pt_len(pt) { return false }' 'if pos>pt_len(pt)+1 { return false }' 16
    mutate KITX kit_ext.blood 'mul_div_u64_safe(avail_px, first, max_first)' 'mul_div_u64_safe(avail_px, first, max_first+1)' 22
    mutate QRYX query_ext.blood 'if a[i] == b[j] { out[w] = a[i];' 'if a[i] == b[j] { out[w] = i;' 10
    mutate QRYX query_ext.blood 'if a[i] != b[i] { return a[i] < b[i] }' 'if a[i] != b[i] { return a[i] > b[i] }' 20
    mutate QRYX query_ext.blood 'return WalCompactRes { overflow:true }' 'break' 49
    mutate LIVE live.blood 'if is_utf8_cont(ch) { continue }' 'if false { continue }' 13
    mutate GFXX gfx_ext.blood 'region_union(d.cur, d.prev)' 'region_union(d.cur, d.cur)' 2
    mutate GFXX gfx_ext.blood 'bw_put(mut bw, 2, 2)' 'bw_put(mut bw, 1, 2)' 40
    mutate GPOS font_gpos.blood 'let lkup_off = gpos_u16_be(tbl, 8)' 'let lkup_off = gpos_u16_be(tbl, 6)' 1
    mutate GPOS font_gpos.blood 'let end=st_off+16+c1_cnt*c2_cnt*(s1+s2)' 'let end=st_off+16+c1_cnt*c2_cnt*s1' 12
    mutate DDYN deflate_dyn.blood 'bw.buf.push_byte((a & 255).to_u8())' 'bw.buf.push_byte((a & 254).to_u8())' 13
    mutate DDYN deflate_dyn.blood 'lens[sym_idx[i].to_u64()] += 1' 'lens[sym_idx[i].to_u64()] += 2' 1
    mutate DMN daemon_core.blood 'if !sealed { return DMN_ERR_UNSEALED }' 'if !sealed { return DMN_ERR_DENIED }' 2
    mutate DMN daemon_core.blood 'if b.shm[slot].owner_cid != cid { return DMN_ERR_DENIED }' 'if b.shm[slot].owner_cid != cid { return DMN_ERR_UNSEALED }' 5
    mutate AAFN aa_font.blood 'if tight { -((size_px + 7) / 14) }' 'if tight { ((size_px + 7) / 14) }' 2
    mutate UIIC ui_theme_icons.blood 'let ink = ensure_contrast(c_hex(0x18202c), pl, CONTRAST_AA_TEXT_X100)' 'let ink = pl' 1
    mutate UIDS ui_desktop.blood 'r.y1 + 30, r.x2 - 4' 'r.y1 + 31, r.x2 - 4' 1
    mutate AUTH auth.blood 'if t.perm_mask != eff_perm || t.screen_mask != eff_screen || t.expires_at != eff_exp || t.prefix_len != eff_plen {' 'if false {' 20
    mutate AUTH auth.blood 'pre.len == path.len || path[pre.len] == 47 || pre[pre.len-1] == 47' true 39
    mutate UIIC ui_theme_icons.blood 'let ac_fg = solve_grad_fg(c_hex(0x0f1a2c), ac, mut ac_bot)' 'let ac_fg = ac' 50
    mutate DMN daemon_core.blood 'kn >= b.children[i].max_restarts.to_u64()' 'kn > b.children[i].max_restarts.to_u64()' 11
    mutate AUDIO audio.blood 'let vu = (peak * 100) / 32768' 'let vu = (peak * 50) / 32768' 19
    mutate KITX kit_ext.blood 'pt.undo_top == 0 || pt.redo_top>=8' 'pt.undo_top == 0 || pt.redo_top==0' 6
    mutate BFS bfs_wal.blood $'prev_seq = seq\n        r.valid_records' $'prev_seq = seq-1\n        r.valid_records' 43
    mutate LINUX linux_abi.blood $'syscall_nr == SYS_PTRACE {\n        return SECCOMP_RET_KILL_PROCESS' $'syscall_nr == SYS_PTRACE {\n        return 0u32' 44
    mutate UIIC ui_theme_icons.blood 'let ac_fg = solve_grad_fg(c_hex(0x0f1a2c), ac, mut ac_bot)' 'let ac_fg = solve_grad_fg(c_hex(0x0f1a2c), ac, mut ac_bot); ac_bot=ac_fg' 110
    mutate DMN daemon_core.blood $'                return false\n            }\n            // Keep crashes' $'                return true\n            }\n            // Keep crashes' 20
    mutate DMN daemon_core.blood 'now_ms < ts || now_ms - ts < 60000' 'now_ms >= ts && now_ms - ts < 60000' 23
    mutate LINUX linux_abi.blood '(openat_flags & OPENAT_WRITE_MASK) == 0' '(openat_flags & 0x80000u32) == 0' 47
    mutate DEEP deep.blood 'stratum == 0 || stratum > 15' 'stratum > 15' 43
    mutate BRTK beos_rt.blood 'rt.wins[win_id].commits = rt_add(rt.wins[win_id].commits,1)' 'rt.wins[win_id].commits = rt_add(rt.wins[win_id].commits,0)' 4
    mutate SBOX sandbox_rt.blood 'if !child.no_new_privs || child.tier > parent.tier { return false }' 'if false { return false }' 2
    mutate OLOL olo_live.blood 'node_actionable(b.apps[i].node_flags[k])' '(b.apps[i].node_flags[k] & FLAG_ENABLED) != 0' 19
    mutate SBOX sandbox_rt.blood 'if now_ns >= s.deadline_ns' 'if now_ns > s.deadline_ns' 23
    mutate OLOL olo_live.blood 'if is_xy_human && !socket_op_allowed(sock_class, peer_uid, console_uid, true) {' 'if false {' 7
    mutate ENTP enterprise_rt.blood 'usb_class==USB_CLASS_HUB && pol.allow_hubs' 'usb_class==USB_CLASS_HID && pol.allow_hubs' 4
    mutate PERF perf_rt.blood 'val <= f.signaled || val > f.submitted' 'val <= f.signaled' 6
    mutate BRTK beos_rt.blood '&& !w.stalled && !w.owner_locked' '&& !w.owner_locked' 7
    mutate BRTK beos_rt.blood '(r.tail + r.count) & RT_INPUT_MASK' 'r.count & RT_INPUT_MASK' 19
    mutate BRTK beos_rt.blood 'let e2 = dll_add(d.e2_ns,dll_gain(e,d.gain_c_q10))' 'let e2 = d.e2_ns' 14
    mutate SBOX sandbox_rt.blood '(resolve_flags & RESOLVE_STRICT_SANDBOX) == RESOLVE_STRICT_SANDBOX' '(resolve_flags & RESOLVE_STRICT_SANDBOX) != 0' 15
    mutate OLOL olo_live.blood 'b.apps[i].tree_epoch != expected_tree_epoch' 'b.apps[i].tree_epoch < expected_tree_epoch' 14
    mutate ENTP enterprise_rt.blood 'rev_is_revoked(revoked, g.grant_id, g.revision)' false 37
    mutate ENTP enterprise_rt.blood 'if p.composite_hid_storage { return USB_VERDICT_DENY }' 'if false { return USB_VERDICT_DENY }' 19
    mutate PERF perf_rt.blood 'let bias0 = if is_top_left_edge(ax, ay, bx, by)' 'let bias0 = if !is_top_left_edge(ax, ay, bx, by)' 18
    mutate BFS bfs_wal.blood 'reflected_table(0x82f63b78)' 'reflected_table(0x82f63b79)' 44
    # Omit the final rollback check without clearing a prior parse error.
    mutate BFS bfs_wal.blood 'if in_txn { r.torn_tail = true }' 'if false { r.torn_tail = true }' 45
    mutate DMN daemon_core.blood 'if b.children[i].half_open {' 'if false {' 28
    mutate PERF perf_rt.blood 'by > ay || (by == ay && bx < ax)' 'by > ay || (by == ay && bx > ax)' 900
    mutate SBOX sandbox_rt.blood 'if w.counts[bucket] == 65535' 'if w.counts[bucket] == 65534' 900
    mutate ENTP enterprise_rt.blood '(c.sender!=0 && c.sender!=sender_id)' false 901
    mutate BFS bfs_wal.blood 'if !in_txn { r.torn_tail = true; break }' 'if !in_txn { continue }' 46
    mutate DMN daemon_core.blood 'now_ms - b.children[i].tripped_at_ms < cooldown_ms' 'now_ms - b.children[i].tripped_at_ms <= cooldown_ms' 30
    mutate AUDIO audio.blood 'if mode == FILT_LOW { clamp_i16(v2) }' 'if mode == FILT_LOW { clamp_i16(v2-v2) }' 21
    mutate AUDIO audio.blood 'target_r: i64 = 16384' 'target_r: i64 = 8192' 24
    mutate REGION region.blood 'let reg = region_collapse_overflow(input)' 'let reg = input' 508
    mutate DESKCALC deskcalc.blood 'while den != 0 {' 'for _: u64 in 0..32 { if den == 0 { break }' 1114
    mutate REGION region.blood 'if reg.overflow { region_from_rect(reg.extents) } else { reg }' reg 503
    mutate LAYOUT layout.blood 'out[i] = hi; frozen[i] = true; froze_any = true' 'out[i] = hi; frozen[i] = true; froze_any = false' 831
    mutate VT500 vt500.blood 'if b0 == 0xed && (b1 < 0x80 || b1 > 0x9f) { return false } // surrogate!' 'if false { return false }' 12007
    mutate VT500 vt500.blood 'if b == 0x07 { v.state = ST_GROUND }' 'if b == 0x07 || b == 0x9c { v.state = ST_GROUND }' 12018
    mutate AUTH auth.blood 'if (r.bloom_bits & mask) != mask { return false }' 'if (r.bloom_bits & mask) == mask { return true }' 36
    mutate AAFN aa_font.blood '0, 0, 8, 18, 38, 85, 146, 193' '0, 0, 9, 18, 38, 85, 146, 193' 12
    mutate AAFN aa_font.blood '0, 0, 8, 10, 20, 47, 61, 47' '0, 0, 7, 10, 20, 47, 61, 47' 8
    mutate HVIF hvif.blood $'if cx != ox || cy != oy { vec_add_edge(mut c, cx, cy, ox, oy) }\n                ox = data[pos]' 'ox = data[pos]' 9
    mutate GPOS font_gpos.blood 'if cov_off+4+count*2>tbl.len' 'if cov_off+4>tbl.len' 22
    mutate GPOS font_gpos.blood 'if cov_off+4+count*6>tbl.len' 'if cov_off+4>tbl.len' 23
    mutate GPOS font_gpos.blood 'if pset_off+2+pvr_cnt*stride>tbl.len' 'if pset_off+2>tbl.len' 24
    mutate GPOS font_gpos.blood 'cov_idx.to_u64() >= pset_cnt || st_off+10+pset_cnt*2>tbl.len' 'cov_idx.to_u64() >= pset_cnt' 25
    mutate GPOS font_gpos.blood 'if end_g < start_g { return -1 } // reject malformed inverted range!' 'if false { return -1 }' 21
    mutate AUTH auth.blood 'if path[j] == 0 || path[j] == 92 { return true }' 'if false { return true }' 32
    mutate SHARE share.blood 'if sl.active && sl.subject_id == tok.subject_id && sl.req_id == req_id {' 'if false {' 8
    mutate RASTER raster.blood 'erf_box_1d_q15(lo, hi, origin + i.to_i32(), s)' 'erf_box_1d_q15(lo, hi, origin + 2*i.to_i32(), s)' 70412
    mutate DESKCALC deskcalc.blood 'let md = max_den.to_u64()' 'let md = max_den.to_u64() / 2' 1114
    mutate VECTOR vector.blood $'w3 * y3.to_i64()) / denom).to_i32()\n        vec_add_edge(mut c, px, py, nx, ny)' $'w3 * y3.to_i64()) / denom).to_i32()\n        vec_add_edge(mut c, px, py, nx, py)' 44
    mutate KIT kit.blood 'win.x = win.restore_x' 'win.x = win.restore_y' 71
    mutate KIT kit.blood 'let hi = x2 - min_w' 'let hi = x2 - min_w - 1' 72
    mutate KIT kit.blood 'now_ms >= dc.last_ms && now_ms - dc.last_ms <= DBLCLICK_MS' '(now_ms < dc.last_ms || now_ms - dc.last_ms <= DBLCLICK_MS)' 78
    mutate KIT kit.blood 'wm_place(mut win, new_work)' 'wm_place(mut win, rect_new(0,0,ww,wh))' 82
}
case $#:$* in
    0:)
        model_cases; stream_cases; session_cases; player_cases
        flush_mutations
        [[ $reported == 195 ]] || fail_build "Incomplete mutation set ($reported)"
        ffi_refusal
        echo "Rejected $((count+1)) faulty builds ($count mutations at check+build and one FFI refusal)" ;;
    1:--stream) stream_cases ;;
    1:--session) session_cases ;;
    1:--player) player_cases ;;
    2:--staged\ *)
        stage=$(cd "$2" && pwd -P)
        stream_cases; session_cases; player_cases ;;
    *) fail_build 'usage: negative.sh [--stream|--session|--player|--staged DIR]' ;;
esac
flush_mutations
