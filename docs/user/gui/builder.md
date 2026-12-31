# Build query

Choose **Search → Build Query…** to edit the conditions as a tree. Pick a **Field**, enter a **Value** and choose **Add condition**. Use **Replace selected** to change a condition.

- **+ All of** requires all conditions in a group.
- **+ Any of** accepts any condition in a group.
- **+ None of** excludes exactly one condition or group.

Choose **Marked for attention** to find [flagged Assets](catalog.md#mark-for-attention). Its value is **marked**. Use **+ None of** to exclude them. Use **+ Any of** to combine this condition with **Review** when either one should match.

For [Needs review](filters.md#state), choose **Review**. The operator is **is** and the value is **pending**. Choose **Add condition**. To exclude Assets with open suggestions, add this condition inside a **+ None of** group.

For a Category path, enter segments such as `["Models", "Cars"]`. Use **Tab** to move between fields. Choose **OK** to apply the query or press **Esc** to leave it unchanged.
