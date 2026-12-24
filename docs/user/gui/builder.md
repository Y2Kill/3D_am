# Build query

Choose **Search → Build…** to edit the conditions as a tree. Pick a **Field**, enter a **Value** and choose **Add condition**. Use **Replace selected** to change a condition.

- **+ AND** requires all conditions in a group.
- **+ OR** accepts any condition in a group.
- **+ NOT** excludes exactly one condition or group.

For [Needs review](filters.md#state), choose **review**. The operator is **eq** and the value is **pending**. Choose **Add condition**. To exclude Assets with open suggestions, add this condition inside a **+ NOT** group.

For a Category path, enter segments such as `["Models", "Cars"]`. Use **Tab** to move between fields. Choose **OK** to apply the query or press **Esc** to leave it unchanged.
