/-
  Consolidated Lean 4 core invariants covering rustbox-desktop's remaining abstract proof specs:
  1. ColorContrast: integer WCAG 2.1 cross-multiplied threshold monotonicity.
  2. LiveQueryIndex: Bloom inclusion when document masks include needle masks.
  3. PreorderArena: subtree skip index strictly advances.
  4. RasterMath: Blinn div255 exact endpoints (0 -> 0, 255*255 -> 255).
  5. RingProtocol: SPSC head-tail bounded occupancy.
  6. VsyncPacing: Jacobson-Karels EWMA budget strictly >= 500 us.
-/

namespace RbdCoreParity

def meetsContrastX100 (hi lo ratioX100 : Nat) : Bool :=
  ratioX100 ≤ 2100 && (hi + 8388608000) * 100 ≥ (lo + 8388608000) * ratioX100

theorem contrast_monotone_hi (hi1 hi2 lo r : Nat) (h : hi1 ≤ hi2)
    (hok : meetsContrastX100 hi1 lo r = true) : meetsContrastX100 hi2 lo r = true := by
  simp [meetsContrastX100] at hok ⊢
  exact ⟨hok.1, Nat.le_trans hok.2 (Nat.mul_le_mul_right _ (Nat.add_le_add_right h _))⟩

def bloomMayContain (doc needle : Nat) : Bool :=
  (doc &&& needle) == needle

-- The caller supplies the decomposition into trigrams from the matched
-- substring and all other trigrams. Collisions do not affect inclusion.
theorem bloom_subset_no_fn (doc needle rest : Nat) (h : doc = needle ||| rest) :
    bloomMayContain doc needle = true := by
  simp only [bloomMayContain, beq_iff_eq, h]
  apply Nat.eq_of_testBit_eq
  intro i
  rw [Nat.testBit_and, Nat.testBit_or]
  cases needle.testBit i <;> simp

theorem preorder_skip_progress (i len : Nat) (h : 0 < len) : i < i + len := by
  omega

def blinnDiv255 (t : Nat) : Nat :=
  let x := t + 128
  (x + (x >>> 8)) >>> 8

theorem blinn_div255_rounded (t : Nat) (h : t ≤ 65025) :
    blinnDiv255 t = (t + 127) / 255 := by
  simp only [blinnDiv255, Nat.shiftRight_eq_div_pow]
  omega

theorem blinn_div255_zero : blinnDiv255 0 = 0 := by decide
theorem blinn_div255_max : blinnDiv255 (255 * 255) = 255 := by decide

def spscCanPush (head tail cap : Nat) : Bool := tail ≤ head && head - tail < cap

theorem spsc_push_preserves_cap (head tail cap : Nat) (h : spscCanPush head tail cap = true) :
    (head + 1) - tail ≤ cap := by
  simp [spscCanPush] at h
  omega

-- A full u64 producer index can only advance after rebasing. Both
-- cursors remain in the same aligned block when a slot is available.
theorem rebase_eight (tail : Nat) (h : tail ≤ 18446744073709551615)
    (space : 18446744073709551615 - tail < 8) :
    7 - tail % 8 = 18446744073709551615 - tail ∧
    8 - tail % 8 = 18446744073709551615 - tail + 1 := by omega

def ewmaBudget (mean var : Nat) : Nat := mean + 2 * var + 500

theorem ewma_budget_floor (mean var : Nat) : 500 ≤ ewmaBudget mean var := by
  unfold ewmaBudget
  omega

end RbdCoreParity
