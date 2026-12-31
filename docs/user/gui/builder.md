# Build query

Choose **Search → Build Query…** to edit the conditions as a tree. Pick a **Field**, enter a **Value** and choose **Add Condition**. Use **Replace Selected** to change a condition.

- **Add Group → All of** requires all conditions in a group.
- **Add Group → Any of** accepts any condition in a group.
- **Add Group → None of** excludes exactly one condition or group.

Choose **Marked for attention** to find [flagged Assets](catalog.md#mark-for-attention). Its value is **marked**. Use **Add Group → None of** to exclude them. Use **Add Group → Any of** to combine this condition with **Review** when either one should match.

For [Needs review](filters.md#state), choose **Review**. The operator is **is** and the value is **pending**. Choose **Add Condition**. To exclude Assets with open suggestions, add this condition inside a **None of** group.

For a Category path, enter segments such as `["Models", "Cars"]`. Use **Tab** to move between fields. Press **Enter** in a nonempty value to add a condition. For a range, Enter in the lower bound moves to the upper bound. Add, replace or clear any edited value before choosing **Search**. Press **Esc** to leave the query unchanged.
