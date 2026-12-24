-- Focused Lean 4 proof mirroring rboxb-desktop/src/wire.blood (zero sorry, zero axioms).
namespace RbdCredit

inductive Actor | human | agent deriving DecidableEq, Repr

structure CreditState where
  credits : Nat
  inFlight : Bool
  controller : Actor
  deriving DecidableEq, Repr

def conserved (s : CreditState) : Prop :=
  s.credits + (if s.inFlight then 1 else 0) = 1

def submit (s : CreditState) (actor : Actor) : Option CreditState :=
  if actor = Actor.agent ∧ s.controller = Actor.human then none
  else if s.credits = 0 then none
  else some { s with credits := s.credits - 1, inFlight := true }

def retire (s : CreditState) : Option CreditState :=
  if !s.inFlight then none
  else some { s with credits := s.credits + 1, inFlight := false }

def takeHuman (s : CreditState) : CreditState :=
  { s with controller := Actor.human }

def giveAgent (s : CreditState) : CreditState :=
  { s with controller := Actor.agent }

theorem submit_conserved {s s' : CreditState} {a : Actor}
    (hc : conserved s) (h : submit s a = some s') : conserved s' := by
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

theorem human_take_blocks_agent (s : CreditState) :
    submit (takeHuman s) Actor.agent = none := by
  simp [submit, takeHuman]

theorem release_allows_agent (s : CreditState) (hc : conserved s) (hfree : s.inFlight = false) :
    (submit (giveAgent s) Actor.agent).isSome = true := by
  unfold conserved at hc
  simp [hfree] at hc
  simp [submit, giveAgent, hc]

theorem double_retire_none {s s' : CreditState} (h : retire s = some s') :
    retire s' = none := by
  unfold retire at h
  split at h
  · contradiction
  · cases h; simp [retire]

end RbdCredit
