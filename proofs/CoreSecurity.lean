-- Unbounded Lean 4.37.1 proofs for core security invariants (zero sorry, zero axioms).
-- Mirrors rboxb-desktop/src/{auth,daemon_core,bfs_wal}.blood.
namespace RbdCoreSecurity

-- 1. Auth token attenuation monotonicity (all unbounded Nat perms/screens/expiry).
structure TokenCap where
  permMask   : Nat
  screenMask : Nat
  expiresAt  : Nat
  deriving DecidableEq, Repr

def capSubset (child parent : TokenCap) : Prop :=
  (child.permMask &&& parent.permMask) = child.permMask ∧
  (child.screenMask &&& parent.screenMask) = child.screenMask ∧
  child.expiresAt ≤ parent.expiresAt

def attenuate (parent : TokenCap) (p s e : Nat) : Option TokenCap :=
  if (p &&& parent.permMask) = p ∧ (s &&& parent.screenMask) = s ∧ e ≤ parent.expiresAt then
    some { permMask := p, screenMask := s, expiresAt := e }
  else
    none

theorem attenuate_monotone {parent child : TokenCap} {p s e : Nat}
    (h : attenuate parent p s e = some child) : capSubset child parent := by
  unfold attenuate at h
  split at h
  · rename_i hc; cases h; exact hc
  · contradiction

theorem capSubset_trans {a b c : TokenCap}
    (hab : capSubset a b) (hbc : capSubset b c) : capSubset a c := by
  obtain ⟨hpa, hsa, hea⟩ := hab
  obtain ⟨hpb, hsb, heb⟩ := hbc
  refine ⟨?_, ?_, Nat.le_trans hea heb⟩
  · rw [← hpa, Nat.and_assoc, hpb, hpa]
  · rw [← hsa, Nat.and_assoc, hsb, hsa]

theorem attenuate_chain_sound {root t1 t2 : TokenCap} {p1 s1 e1 p2 s2 e2 : Nat}
    (h1 : attenuate root p1 s1 e1 = some t1)
    (h2 : attenuate t1 p2 s2 e2 = some t2) : capSubset t2 root :=
  capSubset_trans (attenuate_monotone h2) (attenuate_monotone h1)

-- 2. DaemonBroker cross-client non-interference: owner commit NEVER alters another client!
structure ClientSlot where
  cid      : Nat
  credits  : Nat
  inFlight : Nat
  deriving DecidableEq, Repr

def commitFrame (owner : Nat) (caller : ClientSlot) : Option ClientSlot :=
  if caller.cid ≠ owner then none
  else if caller.credits = 0 then none
  else some { caller with credits := caller.credits - 1, inFlight := caller.inFlight + 1 }

theorem daemon_hijack_rejected {owner : Nat} {caller : ClientSlot}
    (hne : caller.cid ≠ owner) : commitFrame owner caller = none := by
  unfold commitFrame; simp [hne]

theorem daemon_commit_conserves {owner : Nat} {caller caller' : ClientSlot}
    (h : commitFrame owner caller = some caller') :
    caller'.credits + caller'.inFlight = caller.credits + caller.inFlight := by
  unfold commitFrame at h
  split at h
  · contradiction
  · split at h
    · contradiction
    · cases h; dsimp; omega

-- 3. ARIES atomic WAL replay safety (Mohan et al. 1992):
--    trailing uncommitted BEGIN + arbitrary SET_ATTR records NEVER alter committed state!
inductive WalOp where
  | beginTxn
  | setAttr (key val : Nat)
  | commitTxn
  deriving DecidableEq, Repr

structure WalState where
  committed : List (Nat × Nat)
  staged    : List (Nat × Nat)
  inTxn     : Bool
  deriving DecidableEq, Repr

def walStep (s : WalState) (op : WalOp) : WalState :=
  match op with
  | .beginTxn =>
    if s.inTxn then s else { s with staged := [], inTxn := true }
  | .setAttr k v =>
    if s.inTxn then { s with staged := (k, v) :: s.staged }
    else { s with committed := (k, v) :: s.committed }
  | .commitTxn =>
    if s.inTxn then { committed := s.staged ++ s.committed, staged := [], inTxn := false }
    else s

def walReplay (s : WalState) (ops : List WalOp) : WalState :=
  ops.foldl walStep s

def walCommitRollback (s : WalState) : List (Nat × Nat) := s.committed

theorem setAttr_in_txn_preserves_committed (s : WalState) (h : s.inTxn = true) (k v : Nat) :
    (walStep s (.setAttr k v)).committed = s.committed := by
  simp [walStep, h]

theorem uncommitted_attrs_invisible (s : WalState) (h : s.inTxn = true)
    (attrs : List (Nat × Nat)) :
    (walReplay s (attrs.map (fun kv => WalOp.setAttr kv.1 kv.2))).committed = s.committed ∧
    (walReplay s (attrs.map (fun kv => WalOp.setAttr kv.1 kv.2))).inTxn = true := by
  induction attrs generalizing s with
  | nil => simp [walReplay, h]
  | cons kv rest ih =>
    simp only [List.map, walReplay, List.foldl]
    have hs : walStep s (.setAttr kv.1 kv.2) = { s with staged := (kv.1, kv.2) :: s.staged } := by
      simp [walStep, h]
    rw [hs]
    exact ih { s with staged := (kv.1, kv.2) :: s.staged } h

theorem aries_trailing_txn_rollback (s : WalState) (hidle : s.inTxn = false)
    (attrs : List (Nat × Nat)) :
    walCommitRollback (walReplay s (WalOp.beginTxn :: attrs.map (fun kv => WalOp.setAttr kv.1 kv.2))) =
    s.committed := by
  unfold walCommitRollback walReplay
  simp only [List.foldl]
  have hb : walStep s WalOp.beginTxn = { s with staged := [], inTxn := true } := by
    simp [walStep, hidle]
  rw [hb]
  exact (uncommitted_attrs_invisible { s with staged := [], inTxn := true } rfl attrs).1

end RbdCoreSecurity
