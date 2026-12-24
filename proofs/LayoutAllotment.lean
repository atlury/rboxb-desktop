-- Focused Lean 4 proof mirroring rboxb-desktop/src/layout.blood (zero sorry, zero axioms).
namespace RbdLayout

/-- Exact Euclidean floor-division telescoping allotment (Balinski-Young 1982). -/
def allot (delta : Int) (cumWeights : List Int) (totalW : Int) : List Int :=
  let rec go (prevQ : Int) : List Int → List Int
    | [] => []
    | cw :: rest =>
        let q := (delta * cw) / totalW
        (q - prevQ) :: go q rest
  go 0 cumWeights

private theorem go_sum (delta totalW prevQ : Int) (cws : List Int) :
    (allot.go delta totalW prevQ cws).foldl (· + ·) 0 =
      (match cws.getLast? with
       | none => 0
       | some last => (delta * last) / totalW - prevQ) := by
  induction cws generalizing prevQ with
  | nil => simp [allot.go]
  | cons cw rest ih =>
      simp only [allot.go, List.foldl_cons, Int.zero_add]
      have hfold : ∀ (xs : List Int) (acc : Int),
          xs.foldl (· + ·) acc = acc + xs.foldl (· + ·) 0 := by
        intro xs
        induction xs with
        | nil => intro acc; simp
        | cons x xs ihx =>
            intro acc
            simp only [List.foldl_cons, Int.zero_add]
            rw [ihx (acc + x), ihx x]
            omega
      rw [hfold, ih]
      cases rest with
      | nil => simp
      | cons r rs =>
          simp only [List.getLast?_cons_cons]
          cases hlast : (r :: rs).getLast? with
          | none => simp at hlast
          | some last => simp; omega

/-- Zero-seam theorem: if cumulative weights end at `totalW > 0`, shares sum exactly to `delta`. -/
theorem allot_zero_seam (delta totalW : Int) (cws : List Int)
    (hpos : totalW > 0) (hlast : cws.getLast? = some totalW) :
    (allot delta cws totalW).foldl (· + ·) 0 = delta := by
  unfold allot
  rw [go_sum, hlast]
  simp only [Int.sub_zero]
  exact Int.mul_ediv_cancel delta (Int.ne_of_gt hpos)

/-- Work-area clamping for a single axis. -/
def clamp1D (x w lo hi : Int) : Int :=
  let cw := max 0 (min w (hi - lo))
  max lo (min x (hi - cw))

/-- Clamping is strictly idempotent. -/
theorem clamp1D_idempotent (x w lo hi : Int) (hle : lo ≤ hi) :
    let cw := max 0 (min w (hi - lo))
    clamp1D (clamp1D x w lo hi) cw lo hi = clamp1D x w lo hi := by
  simp only [clamp1D]
  omega

/-- Clamped position always satisfies `lo ≤ x' ∧ x' + cw ≤ hi`. -/
theorem clamp1D_bounds (x w lo hi : Int) (hle : lo ≤ hi) :
    let cw := max 0 (min w (hi - lo))
    lo ≤ clamp1D x w lo hi ∧ clamp1D x w lo hi + cw ≤ hi := by
  simp only [clamp1D]
  omega

end RbdLayout
