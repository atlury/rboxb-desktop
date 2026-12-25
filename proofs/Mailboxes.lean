-- Abstract model of the single-owner mailboxes in src/beos_rt.blood.
-- An arbitrary sequence of posts to one window leaves every other queue unchanged.
namespace RbdMailbox

abbrev State := Fin 8 → List Nat

def post (s : State) (w : Fin 8) (event : Nat) : State :=
  fun i => if i = w ∧ (s w).length < 16 then s w ++ [event] else s i

theorem isolated (s : State) (w other : Fin 8) (events : List Nat) (h : other ≠ w) :
    events.foldl (fun st e => post st w e) s other = s other := by
  induction events generalizing s with
  | nil => rfl
  | cons e es ih => simp only [List.foldl_cons, ih]; simp [post, h]

theorem progress (s : State) (w : Fin 8) (e : Nat) (space : (s w).length < 16) :
    post s w e w = s w ++ [e] := by simp [post, space]

theorem full (s : State) (w : Fin 8) (e : Nat) (h : (s w).length = 16) :
    post s w e = s := by funext i; simp [post, h]

theorem bounded (s : State) (w : Fin 8) (e : Nat) (h : ∀ i, (s i).length ≤ 16) :
    ∀ i, (post s w e i).length ≤ 16 := by
  intro i
  unfold post
  split
  · simp only [List.length_append, List.length_singleton]
    omega
  · exact h i

-- The next insertion cannot overwrite any of the outstanding slots.
theorem no_overwrite (tail used k : Nat) (hu : used < 16) (hk : k < used) :
    (tail + used) % 16 ≠ (tail + k) % 16 := by omega

end RbdMailbox
