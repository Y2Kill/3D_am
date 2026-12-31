# Manage tags and categories

Choose **Library → Manage Tags & Categories…** or find it in the [Command Palette](palette.md). The manager stays open while you browse. Right-click a tag or category in [Navigation](navigation.md) or on a [Details](details.md) chip to select it in the manager. A search or filter that hides the value is cleared.

In safe mode or a read-only library you can browse values and counts. **Refresh** reads the library again.

## Tags

**Assets** counts active Assets that carry the tag directly. Different [spellings of one key](filters.md#tag-spellings) count once per Asset. **+K in Trash** counts deleted Assets separately. Select **Mixed spellings** and choose a tag to see each spelling and its counts. **Unused** includes tags with no active Assets.

**Show Assets** applies a tag search to the catalog. It includes synonyms, so the result can be larger than the direct count. For a linked tag, the manager shows both numbers.

- To add a new tag, type it in the search field and choose **Add Tag**. The button is available when no tag or synonym has that name in any case. The new tag appears in the list and in Details suggestions. No Asset changes. **Enter** only searches.
- **Add to Dictionary** keeps a tag available even when no Asset uses it. **Set Main Spelling** changes its label in the library. If another tag or field already uses the name when you edit a label, you can keep both. **Remove from Dictionary** removes the entry and its links. The tag stays on the Assets.
- To make words such as *timber* and *wood* find each other, select both with **Ctrl** or **Shift**, choose the main tag and select **Link as Synonyms**. The count covers distinct Assets across the selection. The other entries become synonyms of the main tag and their existing synonyms follow. If a selected tag was already a synonym of an entry you did not select, that entry stays linked to the main tag. No ZIP changes. **Unlink** removes a connection.
- To rename a tag in files, select it, enter a different tag and choose **Replace on Assets…**. With several tags selected, the main tag is the destination. Only Assets carrying the source tags are included. **Keep old spelling as a synonym** links the names before writing. The link remains even if some writes fail or you stop the job.
- To change *pla* to *PLA* in files, enter *PLA* and choose **Unify Spelling…**. Only Assets with another spelling are included. This leaves the dictionary alone.
- **Remove from Assets…** removes every spelling of the selected key. Synonyms with different keys stay on the Assets.

## Categories

Expand a branch to see its children. **Direct** counts assignments to that exact path. **Branch** includes descendants and counts each Asset once. **Not in library tree** marks a path without a library entry.

Use **Add Path…** to enter one segment per line. A slash within a line is part of the name. **Display Name and Order…** sets the label and sibling order. **Remove from Tree** removes just the library entry. These actions leave Asset paths in place.

**Rename / Move Branch…** changes paths in the Assets, including child paths. Enter the complete destination, one segment per line. Moving a branch into itself or a descendant is blocked. An existing destination requires confirmation. Duplicate paths collapse into one. Moving *Sci-fi* leaves *Sci-fi old* alone. No files or ZIPs move on disk.

## Fields

The list shows each library definition, its type, unit, scopes and the number of Assets with a value. Plugin fields are view only.

**Add Field…** creates a definition. Choose **List** for one choice or **List with several choices** for more than one. Enter a non-empty option label that differs from every active label, including case. The program assigns a permanent code. Hover over a choice to see its code. Reusing a deprecated label creates a separate choice. You can rename it, add an enumeration option or mark an option deprecated. **Update Definitions on Assets…** offers to write the current definition to Assets that already contain it.

**Remove Definition…** deletes the library entry. Embedded definitions and values remain. **Clear Values on Assets…** removes Asset-level values and keeps the definition. Group and file values stay in place.

## Review file changes

Actions that rewrite ZIPs open the [bulk plan](bulk-edit.md#review-changes). Check the rewrite count, errors and skipped Assets before choosing **Start changes**. There is no undo. Drafts on affected Assets are handled first. Cancelling the plan leaves any drafts already written in place.

Assets in [Trash](trash.md) keep their old values. Keeping a synonym during replacement lets the new name find them after restoration. Multiple source tags run as successive jobs. After an interruption, review any remaining replacements again.
