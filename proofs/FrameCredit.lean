-- Focused Lean 4 proof mirroring rboxb-desktop/src/wire.blood (zero sorry, zero axioms).
namespace RbdCredit

inductive Actor | human | agent deriving DecidableEq, Repr

structure CreditState where
  credits : Nat
  inFlight : Bool
  controller : Actor
  latest : Nat
  drawn : Nat
  deriving DecidableEq, Repr

def conserved (s : CreditState) : Prop :=
  s.credits + (if s.inFlight then 1 else 0) = 1 ∧ s.drawn ≤ s.latest

def resize (s : CreditState) (epoch : Nat) := {s with latest := max s.latest epoch}

theorem resize_conserved {s : CreditState} (hc : conserved s) (e : Nat) : conserved (resize s e) :=
  ⟨hc.1, Nat.le_trans hc.2 (Nat.le_max_left _ _)⟩

def submit (s : CreditState) (actor : Actor) (epoch : Nat) : Option CreditState :=
  if actor = Actor.agent ∧ s.controller = Actor.human then none
  else if s.credits = 0 ∨ s.inFlight then none
  else some { s with credits := s.credits - 1, inFlight := true, latest := max s.latest epoch, drawn := max s.latest epoch }

def retire (s : CreditState) : Option CreditState :=
  if !s.inFlight then none
  else some { s with credits := s.credits + 1, inFlight := false }

def takeHuman (s : CreditState) : CreditState :=
  { s with controller := Actor.human }

def giveAgent (s : CreditState) : CreditState :=
  { s with controller := Actor.agent }

theorem submit_conserved {s s' : CreditState} {a : Actor} {e : Nat}
    (hc : conserved s) (h : submit s a e = some s') : conserved s' := by
  unfold submit at h
  split at h
  · contradiction
  · split at h
    · contradiction
    · cases h
      unfold conserved at *
      cases hb : s.inFlight <;> simp [hb] at hc ⊢ <;> omega

theorem retire_conserved {s s' : CreditState}
    (hc : conserved s) (h : retire s = some s') : conserved s' := by
  unfold retire at h
  split at h
  · contradiction
  · rename_i hfl
    cases h
    unfold conserved at *
    have htrue : s.inFlight = true := by
      cases hb : s.inFlight <;> simp [hb] at hfl ⊢
    simp [htrue] at hc ⊢
    omega

theorem human_take_blocks_agent (s : CreditState) (e : Nat) :
    submit (takeHuman s) Actor.agent e = none := by
  simp [submit, takeHuman]

theorem release_allows_agent (s : CreditState) (e : Nat) (hc : conserved s) (hfree : s.inFlight = false) :
    (submit (giveAgent s) Actor.agent e).isSome = true := by
  unfold conserved at hc
  simp [hfree] at hc
  simp [submit, giveAgent, hc.1, hfree]

theorem latest_drawn {s t : CreditState} {a : Actor} {e : Nat} (h : submit s a e = some t) :
    t.drawn = max s.latest e ∧ t.drawn = t.latest := by
  unfold submit at h
  split at h
  · contradiction
  · split at h
    · contradiction
    · cases h; exact ⟨rfl,rfl⟩

theorem double_retire_none {s s' : CreditState} (h : retire s = some s') :
    retire s' = none := by
  unfold retire at h
  split at h
  · contradiction
  · cases h; simp [retire]

-- Taking control does not revoke or duplicate an already-admitted frame.
theorem takeover_retirable {s : CreditState} (hc : conserved s) (pending : s.inFlight = true) :
    ∃ r, retire (takeHuman s) = some r ∧ r.controller = .human ∧
      r.credits = 1 ∧ r.inFlight = false ∧ r.drawn = s.drawn := by
  simp [conserved, pending] at hc
  simp [retire, takeHuman, pending, hc.1]

end RbdCredit
