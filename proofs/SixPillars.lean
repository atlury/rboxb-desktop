-- Abstract arithmetic and transition lemmas for selected runtime models.
-- Mirrors rboxb-desktop/src/{sandbox_rt,perf_rt,beos_rt,enterprise_rt}.blood.
namespace RbdSixPillars

-- 1. SandboxSpec monotonic privilege derivation forms a genuine partial order
--    on the subdomain with noNewPrivs enabled.
structure SandboxSpec where
  tier       : Nat
  landlock   : Nat
  nsFlags    : Nat
  memLimitMb : Nat
  cpuPct     : Nat
  maxFds     : Nat
  maxProcs   : Nat
  noNewPrivs : Bool
  deriving DecidableEq, Repr

def canDerive (parent child : SandboxSpec) : Prop :=
  child.noNewPrivs = true ∧
  child.tier ≤ parent.tier ∧
  (child.landlock &&& parent.landlock) = child.landlock ∧
  (child.nsFlags &&& parent.nsFlags) = parent.nsFlags ∧
  child.memLimitMb ≤ parent.memLimitMb ∧
  child.cpuPct ≤ parent.cpuPct ∧
  child.maxFds ≤ parent.maxFds ∧
  child.maxProcs ≤ parent.maxProcs

theorem sandbox_derive_refl (s : SandboxSpec) (hnn : s.noNewPrivs = true) :
    canDerive s s := by
  refine ⟨hnn, Nat.le_refl _, ?_, ?_, Nat.le_refl _, Nat.le_refl _, Nat.le_refl _, Nat.le_refl _⟩
  · exact Nat.and_self s.landlock
  · exact Nat.and_self s.nsFlags

theorem sandbox_derive_trans {a b c : SandboxSpec}
    (hab : canDerive a b) (hbc : canDerive b c) : canDerive a c := by
  obtain ⟨_, hbt, hbl, hbn, hbm, hbc_cpu, hbf, hbp⟩ := hab
  obtain ⟨hcn, hct, hcl, hcn_ns, hcm, hcc, hcf, hcp⟩ := hbc
  refine ⟨hcn, Nat.le_trans hct hbt, ?_, ?_,
          Nat.le_trans hcm hbm, Nat.le_trans hcc hbc_cpu,
          Nat.le_trans hcf hbf, Nat.le_trans hcp hbp⟩
  · rw [← hcl, Nat.and_assoc, hbl, hcl]
  · rw [← hbn, ← Nat.and_assoc, hcn_ns, hbn]

theorem sandbox_derive_antisymm {a b : SandboxSpec}
    (hab : canDerive a b) (hba : canDerive b a) : a = b := by
  obtain ⟨hbn, hbt, hbl, hbn_ns, hbm, hbc, hbf, hbp⟩ := hab
  obtain ⟨han, hat, hal, han_ns, ham, hac, haf, hap⟩ := hba
  have ht : a.tier = b.tier := Nat.le_antisymm hat hbt
  have hm : a.memLimitMb = b.memLimitMb := Nat.le_antisymm ham hbm
  have hcp : a.cpuPct = b.cpuPct := Nat.le_antisymm hac hbc
  have hf : a.maxFds = b.maxFds := Nat.le_antisymm haf hbf
  have hp : a.maxProcs = b.maxProcs := Nat.le_antisymm hap hbp
  have hnn : a.noNewPrivs = b.noNewPrivs := by rw [han, hbn]
  have hl : a.landlock = b.landlock := by
    calc a.landlock = a.landlock &&& b.landlock := hal.symm
      _ = b.landlock &&& a.landlock := Nat.and_comm _ _
      _ = b.landlock := hbl
  have hn : a.nsFlags = b.nsFlags := by
    calc a.nsFlags = b.nsFlags &&& a.nsFlags := hbn_ns.symm
      _ = a.nsFlags &&& b.nsFlags := Nat.and_comm _ _
      _ = b.nsFlags := han_ns
  cases a; cases b; simp_all

-- 2. Timeline fence submissions fail at u64 exhaustion.
structure TimelineFence where
  submitted : Nat
  signaled  : Nat
  deriving DecidableEq, Repr

def fenceInv (f : TimelineFence) : Prop := f.signaled ≤ f.submitted

def fenceSubmit (f : TimelineFence) : Option TimelineFence :=
  if f.submitted = 18446744073709551615 then none
  else some { f with submitted := f.submitted + 1 }

def fenceSignal (f : TimelineFence) (val : Nat) : Option TimelineFence :=
  if val > f.signaled ∧ val ≤ f.submitted then some { f with signaled := val } else none

def safeToReuse (f : TimelineFence) (bufFence : Nat) : Prop := bufFence ≤ f.signaled

theorem fence_submit_preserves {f g : TimelineFence} (h : fenceInv f)
    (fits : f.submitted ≤ 18446744073709551615) (ok : fenceSubmit f = some g) :
    fenceInv g ∧ g.submitted = f.submitted + 1 ∧ g.submitted ≤ 18446744073709551615 := by
  unfold fenceSubmit at ok
  split at ok
  · contradiction
  · cases ok; unfold fenceInv at *; dsimp; omega

theorem fence_exhausted (f : TimelineFence) (h : f.submitted = 18446744073709551615) :
    fenceSubmit f = none := by simp [fenceSubmit, h]

theorem fence_signal_preserves {f f' : TimelineFence} {val : Nat}
    (hs : fenceSignal f val = some f') : fenceInv f' := by
  unfold fenceSignal at hs
  split at hs
  · cases hs; unfold fenceInv; dsimp; omega
  · contradiction

theorem fence_signal_monotone {f f' : TimelineFence} {val : Nat}
    (hs : fenceSignal f val = some f') : f.signaled < f'.signaled := by
  unfold fenceSignal at hs
  split at hs
  · cases hs; dsimp; omega
  · contradiction

theorem fence_reuse_implies_submitted {f : TimelineFence} {bf : Nat}
    (hinv : fenceInv f) (hr : safeToReuse f bf) : bf ≤ f.submitted := by
  unfold fenceInv safeToReuse at *; omega

-- 3. Logical ring positions (physical cursor rebasing is in CoreParity).
structure RingIdx where
  head : Nat
  tail : Nat
  cap  : Nat
  deriving DecidableEq, Repr

def ringInv (r : RingIdx) : Prop := r.tail ≤ r.head ∧ r.head - r.tail ≤ r.cap

def ringPush (r : RingIdx) : Option RingIdx :=
  if r.tail ≤ r.head ∧ r.head - r.tail < r.cap then some { r with head := r.head + 1 } else none

def ringPop (r : RingIdx) : Option RingIdx :=
  if r.tail < r.head ∧ r.head - r.tail ≤ r.cap then some { r with tail := r.tail + 1 } else none

theorem ring_push_preserves {r r' : RingIdx} (h : ringInv r) (hp : ringPush r = some r') :
    ringInv r' := by
  unfold ringPush at hp
  split at hp
  · cases hp; unfold ringInv at *; dsimp; omega
  · contradiction

theorem ring_pop_preserves {r r' : RingIdx} (h : ringInv r) (hp : ringPop r = some r') :
    ringInv r' := by
  unfold ringPop at hp
  split at hp
  · cases hp; unfold ringInv at *; dsimp; omega
  · contradiction

-- 4. Top-left fill rule (D3D11/Vulkan / Pineda 1988): every non-degenerate shared edge
--    with opposite orientation (-dx, -dy) belongs to EXACTLY ONE adjacent triangle!
def isTopLeft (dx dy : Int) : Bool := (dy == 0 && dx > 0) || (dy < 0)

theorem top_left_partition (dx dy : Int) (hne : dx ≠ 0 ∨ dy ≠ 0) :
    isTopLeft dx dy ≠ isTopLeft (-dx) (-dy) := by
  unfold isTopLeft
  by_cases hlt : dy < 0
  · have h1 : ¬(-dy = 0) := by omega
    simp [hlt, h1]; omega
  · by_cases hgt : dy > 0
    · have h1 : ¬(dy = 0) := by omega
      simp [hlt, h1, hgt]
    · have hdz : dy = 0 := by omega
      subst hdz
      have hdx : dx ≠ 0 := by cases hne with | inl h => exact h | inr h => contradiction
      by_cases hp : dx > 0
      · simp [hp]; omega
      · simp [hp]; omega

-- 5. Window age predicate only. Duplicate rejection is a separate check.
def rfc6479TooOld (W lastSeq seq : Nat) : Bool := decide (seq + W ≤ lastSeq)

theorem rfc6479_rejects_old (W lastSeq seq : Nat) (h : seq + W ≤ lastSeq) :
    rfc6479TooOld W lastSeq seq = true := by
  unfold rfc6479TooOld; simp [h]

theorem rfc6479_in_window_not_too_old (W lastSeq seq : Nat) (h : lastSeq < seq + W) :
    rfc6479TooOld W lastSeq seq = false := by
  unfold rfc6479TooOld; simp; omega

-- Compare endpoints directly, even for opposite i32 endpoints.
def edge (ax ay bx endY : Int) := decide (endY < ay ∨ (endY = ay ∧ bx > ax))

theorem compare_is_top_left (ax ay bx endY : Int) :
    edge ax ay bx endY = isTopLeft (bx-ax) (endY-ay) := by
  apply Bool.eq_iff_iff.mpr
  simp [edge, isTopLeft]
  omega

def acceptsPeer (bound sender : Nat) : Prop :=
  sender ≠ 0 ∧ (bound = 0 ∨ bound = sender)

theorem channel_isolation (bound a b : Nat) (set : bound ≠ 0)
    (ha : acceptsPeer bound a) (hb : acceptsPeer bound b) : a = b :=
  (ha.2.resolve_left set).symm.trans (hb.2.resolve_left set)

def scheduleBucket (count : Nat) : Option Nat :=
  if count = 65535 then none else some (count+1)

theorem bucket_fits {count next : Nat} (h : count ≤ 65535)
    (accepted : scheduleBucket count = some next) :
    next = count + 1 ∧ next ≤ 65535 := by
  unfold scheduleBucket at accepted
  split at accepted
  · contradiction
  · cases accepted; omega

end RbdSixPillars
