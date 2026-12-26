-- A snapshot describes both planes after the same atomic commit, including
-- any plane retained from the previous frame. Images identify distinct storage.
namespace Scanout

inductive Plane | primary | overlay
structure Held where
  image : Nat
  version : Nat

abbrev Snapshot := Plane → Option Held
structure State where
  live : Snapshot
  queued : Option Snapshot
  ticket : Nat
  pixels : Nat → Nat
  stopped : Bool

def held (s : State) (b : Held) : Prop :=
  ∃ p, s.live p = some b ∨ ∃ f, s.queued = some f ∧ f p = some b

def free (s : State) (i : Nat) : Prop := ∀ b, held s b → b.image ≠ i
def stable (s : State) : Prop := ∀ b, held s b → s.pixels b.image = b.version

inductive Step : State → State → Prop
  | draw (s : State) (i : Nat) (running : s.stopped = false) (h : free s i) :
      Step s {s with pixels := fun j => if j = i then s.pixels j + 1 else s.pixels j}
  | submit (s : State) (f : Snapshot) (running : s.stopped = false)
      (idle : s.queued = none) (ready : ∀ p b, f p = some b → s.pixels b.image = b.version) :
      Step s {s with queued := some f, ticket := s.ticket + 1}
  | flip (s : State) (f : Snapshot) (token : Nat) (running : s.stopped = false)
      (matchToken : token = s.ticket) (pending : s.queued = some f) :
      Step s {s with live := f, queued := none}
  | timeout (s : State) (running : s.stopped = false) :
      Step s {s with stopped := true}

theorem preserved {s t : State} (inv : stable s) (step : Step s t) : stable t := by
  intro b hb
  cases step with
  | draw i _ h => exact (ite_eq_right (h b hb)).trans (inv b hb)
  | submit f _ _ ready =>
    obtain ⟨p, hp | ⟨g, hg, hp⟩⟩ := hb
    · exact inv b ⟨p, .inl hp⟩
    · change some f = some g at hg
      cases hg
      exact ready p b hp
  | flip f _ _ _ pending =>
    obtain ⟨p, hp | ⟨_, impossible, _⟩⟩ := hb
    · exact inv b ⟨p, .inr ⟨f, pending, hp⟩⟩
    · cases impossible
  | timeout _ => exact inv b hb

inductive Reachable : State → Prop
  | start (p : Nat → Nat) : Reachable ⟨fun _ => none, none, 0, p, false⟩
  | next {s t : State} : Reachable s → Step s t → Reachable t

theorem noOverwrites {s : State} (path : Reachable s) : stable s := by
  induction path with
  | start => simp [stable, held]
  | next _ step ih => exact preserved ih step

theorem timeoutStops {s t : State} (h : s.stopped = true) : ¬ Step s t := by
  intro step
  cases step <;> simp_all

def disable (f : Snapshot) : Snapshot
  | .primary => f .primary
  | .overlay => none

theorem disablingHeld (s : State) (b : Held) (live : s.live .overlay = some b) (stop : Bool) :
    ¬ free {s with queued := some (disable s.live), stopped := stop} b.image := by
  exact fun h => h b ⟨.overlay, .inl live⟩ rfl

theorem acquireSafe (s : State) (i : Nat)
    (live : ∀ p b, s.live p = some b → b.image ≠ i)
    (next : ∀ f p b, s.queued = some f → f p = some b → b.image ≠ i) :
    free s i := by
  rintro b ⟨p, h | ⟨f, hf, h⟩⟩
  · exact live p b h
  · exact next f p b hf h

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
