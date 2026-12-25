-- One plane. Buffer indices identify distinct storage. Versions represent complete
-- writes. Only a genuine display flip can retire the prior scanout.
namespace Scanout

structure Held where
  image : Nat
  version : Nat

structure State where
  live : Option Held
  queued : Option Held
  ticket : Nat
  pixels : Nat → Nat

def free (s : State) (i : Nat) : Prop :=
  (∀ b, s.live = some b → b.image ≠ i) ∧ (∀ b, s.queued = some b → b.image ≠ i)

def stable (s : State) : Prop :=
  ∀ b, s.live = some b ∨ s.queued = some b → s.pixels b.image = b.version

inductive Step : State → State → Prop
  | draw (s : State) (i : Nat) (h : free s i) :
      Step s {s with pixels := fun j => if j = i then s.pixels j + 1 else s.pixels j}
  | submit (s : State) (i : Nat) (idle : s.queued = none) (h : free s i) :
      Step s {s with queued := some ⟨i, s.pixels i⟩, ticket := s.ticket + 1}
  | flip (s : State) (b : Held) (token : Nat)
      (matchToken : token = s.ticket) (pending : s.queued = some b) :
      Step s {s with live := some b, queued := none}
  | disable (s : State) (idle : s.queued = none) :
      Step s {s with live := none}

theorem preserved {s t : State} (inv : stable s) (step : Step s t) : stable t := by
  intro b protectedImage
  cases step with
  | draw i h =>
    change s.live = some b ∨ s.queued = some b at protectedImage
    have ne : b.image ≠ i := protectedImage.elim (h.1 b) (h.2 b)
    exact (ite_eq_right ne).trans (inv b protectedImage)
  | submit i idle h =>
    rcases protectedImage with live | queued
    · exact inv b (.inl live)
    · cases Option.some.inj queued
      rfl
  | flip held token same pending =>
    rcases protectedImage with live | impossible
    · exact inv b (.inr (pending.trans live))
    · cases impossible
  | disable idle =>
    rcases protectedImage with impossible | queued
    · cases impossible
    · exact inv b (.inr queued)

inductive Reachable : State → Prop
  | start (p : Nat → Nat) : Reachable ⟨none, none, 0, p⟩
  | next {s t : State} : Reachable s → Step s t → Reachable t

theorem noOverwrites {s : State} (path : Reachable s) : stable s := by
  induction path with
  | start => simp [stable]
  | next _ step ih => exact preserved ih step

-- Relate the adapter's two indices to both possible KMS states. A delayed
-- acknowledgement may leave the adapter behind the hardware. The preceding
-- image can only be acquired early after a matching acknowledgement.
theorem acquireSafe (s : State) (latest prior : Held) (i : Nat) (pending : Bool)
    (kms : (pending = true ∧ s.live = some prior ∧ s.queued = some latest) ∨
           (s.live = some latest ∧ s.queued = none))
    (driver : latest.image ≠ i)
    (guarded : pending = true → prior.image ≠ i) :
    free s i := by
  rcases kms with ⟨waiting, live, next⟩ | ⟨live, next⟩
  · simp [free, live, next, driver, guarded waiting]
  · simp [free, live, next, driver]

-- Kernel events carry the low 32 bits of the vblank sequence. Assume the
-- event and each reference are less than half a counter cycle apart.
def delta32 (a b : Nat) : Nat :=
  (a % 4294967296 + 4294967296 - b % 4294967296) % 4294967296

theorem sequenceCheck (prev event current : Nat)
    (prevNear : prev < event + 2147483648) (nextNear : event < prev + 2147483648)
    (eventNear : event < current + 2147483648) (sampleNear : current < event + 2147483648) :
    (event % 4294967296 ≠ prev % 4294967296 ∧
      delta32 event prev ≤ 2147483647 ∧ delta32 current event ≤ 2147483647) ↔
      prev < event ∧ event ≤ current := by
  unfold delta32
  omega

end Scanout
