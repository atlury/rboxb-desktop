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

def pop (s : State) (w : Fin 8) : State :=
  fun i => if i = w then (s i).tail else s i

theorem dequeue (s : State) (w : Fin 8) (e : Nat) (xs : List Nat)
    (h : s w = e :: xs) : pop s w w = xs := by simp [pop, h]

theorem pop_isolated (s : State) (w i : Fin 8) (h : i ≠ w) :
    pop s w i = s i := by simp [pop, h]

def slot (tail k : Nat) := (tail + k) &&& 15

theorem masked (tail k : Nat) : slot tail k = (tail + k) % 16 := by
  exact Nat.and_two_pow_sub_one_eq_mod (tail + k) 4

theorem insert_fresh (tail used k : Nat) (h : used < 16) (live : k < used) :
    slot tail used ≠ slot tail k := by
  rw [masked, masked]
  exact no_overwrite tail used k h live

theorem pop_preserves_slot (tail k : Nat) :
    slot (slot tail 1) k = slot tail (k+1) := by
  simp only [masked]
  omega

end RbdMailbox
