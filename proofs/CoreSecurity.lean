-- Abstract projection of selected checks. Parsing, OS isolation and scheduling are external.
-- Mirrors rboxb-desktop/src/{auth,daemon_core,bfs_wal}.blood.
namespace RbdCoreSecurity

-- 1. Auth token attenuation monotonicity (all unbounded Nat perms/screens/expiry).
structure TokenCap where
  permMask   : Nat
  screenMask : Nat
  expiresAt  : Nat
  path : List UInt8
  deriving DecidableEq, Repr

def pathWithin (base path : List UInt8) : Prop :=
  base <+: path ∧ (base = path ∨ base.getLast? = some 47 ∨ (base ++ [47]) <+: path)

instance (base path : List UInt8) : Decidable (pathWithin base path) := by
  unfold pathWithin
  infer_instance

theorem pathWithin_trans {a b c : List UInt8} (ab : pathWithin a b)
    (bc : pathWithin b c) : pathWithin a c := by
  refine ⟨ab.1.trans bc.1, ?_⟩
  rcases ab.2 with h | h | h
  · subst b; exact bc.2
  · exact Or.inr (Or.inl h)
  · exact Or.inr (Or.inr (h.trans bc.1))

def capSubset (child parent : TokenCap) : Prop :=
  (child.permMask &&& parent.permMask) = child.permMask ∧
  (child.screenMask &&& parent.screenMask) = child.screenMask ∧
  child.expiresAt ≤ parent.expiresAt ∧ pathWithin parent.path child.path

-- The parser supplies the result of has_dotdot, including NULs and backslashes.
def attenuate (parent : TokenCap) (p s e : Nat) (path : List UInt8)
    (unsafePath : Bool) (depth : Nat) : Option TokenCap :=
  if (p &&& parent.permMask) = p ∧ (s &&& parent.screenMask) = s ∧ e ≤ parent.expiresAt ∧
      pathWithin parent.path path ∧ parent.path ≠ [] ∧ path.length ≤ 16 ∧ depth < 4 ∧
      unsafePath = false then
    some { permMask := p, screenMask := s, expiresAt := e, path := path }
  else
    none

theorem attenuate_monotone {parent child : TokenCap} {p s e : Nat}
    {path : List UInt8} {bad : Bool} {depth : Nat}
    (h : attenuate parent p s e path bad depth = some child) : capSubset child parent := by
  unfold attenuate at h
  split at h
  · rename_i hc; cases h; exact ⟨hc.1, hc.2.1, hc.2.2.1, hc.2.2.2.1⟩
  · contradiction

theorem capSubset_trans {a b c : TokenCap}
    (hab : capSubset a b) (hbc : capSubset b c) : capSubset a c := by
  obtain ⟨hpa, hsa, hea, pa⟩ := hab
  obtain ⟨hpb, hsb, heb, pb⟩ := hbc
  refine ⟨?_, ?_, Nat.le_trans hea heb, pathWithin_trans pb pa⟩
  · rw [← hpa, Nat.and_assoc, hpb, hpa]
  · rw [← hsa, Nat.and_assoc, hsb, hsa]

theorem attenuate_chain_sound {root t1 t2 : TokenCap} {p1 s1 e1 p2 s2 e2 : Nat}
    {a b : List UInt8} {x y : Bool} {d f : Nat}
    (h1 : attenuate root p1 s1 e1 a x d = some t1)
    (h2 : attenuate t1 p2 s2 e2 b y f = some t2) : capSubset t2 root :=
  capSubset_trans (attenuate_monotone h2) (attenuate_monotone h1)

-- 2. After a live client and slot have been resolved, commit updates only owner credit fields.
structure ClientSlot where
  cid      : Nat
  credits  : Nat
  inFlight : Nat
  deriving DecidableEq, Repr

def commitFrame (owner epoch : Nat) (caller : ClientSlot) : Option ClientSlot :=
  if caller.cid ≠ owner then none
  else if epoch = 4294967295 ∨ caller.credits = 0 then none
  else some { caller with credits := caller.credits - 1, inFlight := caller.inFlight + 1 }

theorem daemon_hijack_rejected {owner epoch : Nat} {caller : ClientSlot}
    (hne : caller.cid ≠ owner) : commitFrame owner epoch caller = none := by
  unfold commitFrame; simp [hne]

theorem daemon_commit_conserves {owner epoch : Nat} {caller caller' : ClientSlot}
    (h : commitFrame owner epoch caller = some caller') :
    caller'.credits + caller'.inFlight = caller.credits + caller.inFlight := by
  unfold commitFrame at h
  split at h
  · contradiction
  · split at h
    · contradiction
    · cases h; dsimp; omega

def updateSlot (slots : Fin 8 → ClientSlot) (chosen : Fin 8) (value : ClientSlot) :=
  fun i => if i = chosen then value else slots i

theorem unchanged_credit (slots : Fin 8 → ClientSlot) (chosen other : Fin 8)
    (h : other ≠ chosen) (value : ClientSlot) :
    updateSlot slots chosen value other = slots other := by simp [updateSlot, h]

theorem retire_fits (s : ClientSlot) (total : s.credits + s.inFlight = 4)
    (pending : 0 < s.inFlight) :
    s.credits < 4 ∧ (s.credits + 1) + (s.inFlight - 1) = 4 := by omega

-- 3. Model wal_v2_replay_atomic's visible count and committed byte boundary.
-- CRC, name and record validation are inputs from the decoder.
inductive WalOp | beginTxn | setAttr | delAttr | delEntry | commitTxn
  deriving DecidableEq

structure Record where
  op : WalOp
  seq : Nat
  stop : Nat
  valid : Bool
  crcOK : Bool

structure WalState where
  committed : Nat
  pending : Nat
  lastEnd : Nat
  prev : Nat
  inTxn : Bool
  torn : Bool

def walStep (s : WalState) (r : Record) : WalState :=
  if s.torn then s
  else if !r.valid || !r.crcOK || r.seq ≤ s.prev then { s with torn := true }
  else match r.op with
    | .beginTxn =>
      if s.inTxn then { s with torn := true } else { s with prev := r.seq, inTxn := true }
    | .commitTxn =>
      if s.inTxn then { s with committed := s.pending, lastEnd := r.stop, prev := r.seq, inTxn := false }
      else { s with torn := true }
    | _ =>
      if s.inTxn then { s with pending := s.pending + 1, prev := r.seq }
      else { s with committed := s.pending + 1, pending := s.pending + 1, lastEnd := r.stop, prev := r.seq }

def finish (s : WalState) := {s with torn := s.torn || s.inTxn}

theorem torn_barrier (s : WalState) (h : s.torn = true) (rs : List Record) :
    rs.foldl walStep s = s := by
  induction rs with
  | nil => rfl
  | cons r _ ih =>
    simp only [List.foldl]
    rw [show walStep s r = s by simp [walStep, h]]
    exact ih

theorem reject_invalid (s : WalState) (r : Record)
    (h : r.valid = false ∨ r.crcOK = false ∨ r.seq ≤ s.prev ∨
      (r.op = .beginTxn ∧ s.inTxn) ∨ (r.op = .commitTxn ∧ s.inTxn = false)) :
    walStep s r = {s with torn := true} := by
  cases s with
  | mk a b c d t broken =>
    cases broken
    · simp only at h
      rcases h with h | h | h | ⟨h, ht⟩ | ⟨h, ht⟩ <;> simp [walStep, *]
    · simp [walStep]

theorem uncommitted_attrs_invisible (s : WalState) (h : s.inTxn = true)
    (rs : List Record) (nc : ∀ r ∈ rs, r.op ≠ .commitTxn) :
    let t := finish (rs.foldl walStep s)
    t.committed = s.committed ∧ t.lastEnd = s.lastEnd ∧ t.torn = true := by
  induction rs generalizing s with
  | nil => simp [finish, h]
  | cons r rs ih =>
    have n := nc r (by simp)
    have keep : (walStep s r).committed = s.committed ∧ (walStep s r).lastEnd = s.lastEnd ∧
        (walStep s r).inTxn = true := by
      unfold walStep
      split
      · exact ⟨rfl,rfl,h⟩
      split
      · exact ⟨rfl,rfl,h⟩
      cases op : r.op <;> simp [h, op] at n ⊢
    simp only [List.foldl]
    obtain ⟨a,b,c⟩ := ih (walStep s r) keep.2.2 (fun x hx => nc x (by simp [hx]))
    exact ⟨a.trans keep.1, b.trans keep.2.1, c⟩

end RbdCoreSecurity
