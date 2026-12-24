-- Focused Lean 4 proof mirroring rboxb-desktop/src/region.blood (zero sorry, zero axioms).
namespace RbdRegion

structure Rect where
  x1 : Int
  y1 : Int
  x2 : Int
  y2 : Int
  deriving DecidableEq, Repr

def contains (r : Rect) (x y : Int) : Prop :=
  r.x1 ≤ x ∧ x < r.x2 ∧ r.y1 ≤ y ∧ y < r.y2

def empty (r : Rect) : Bool := r.x1 ≥ r.x2 || r.y1 ≥ r.y2

def intersect (a b : Rect) : Rect :=
  let x1 := max a.x1 b.x1
  let y1 := max a.y1 b.y1
  let x2 := min a.x2 b.x2
  let y2 := min a.y2 b.y2
  if x1 < x2 ∧ y1 < y2 then { x1, y1, x2, y2 } else { x1 := 0, y1 := 0, x2 := 0, y2 := 0 }

/-- Membership in `intersect a b` equals `contains a ∧ contains b`. -/
theorem mem_intersect (a b : Rect) (x y : Int) :
    contains (intersect a b) x y ↔ contains a x y ∧ contains b x y := by
  unfold intersect contains
  dsimp only
  by_cases h : max a.x1 b.x1 < min a.x2 b.x2 ∧ max a.y1 b.y1 < min a.y2 b.y2
  · simp [h]; omega
  · simp [h]; omega

/-- Intersection is commutative. -/
theorem intersect_comm (a b : Rect) : intersect a b = intersect b a := by
  unfold intersect
  have hx1 : max a.x1 b.x1 = max b.x1 a.x1 := by omega
  have hy1 : max a.y1 b.y1 = max b.y1 a.y1 := by omega
  have hx2 : min a.x2 b.x2 = min b.x2 a.x2 := by omega
  have hy2 : min a.y2 b.y2 = min b.y2 a.y2 := by omega
  rw [hx1, hy1, hx2, hy2]

/-- Strictly separated canonical spans share zero X coordinates. -/
theorem canonical_spans_disjoint {a b : Rect} (hsep : a.x2 ≤ b.x1) (x y : Int) :
    ¬ (contains a x y ∧ contains b x y) := by
  unfold contains
  omega

end RbdRegion
