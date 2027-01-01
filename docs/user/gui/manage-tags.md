# Manage tags and categories

Choose **Library → Manage Tags & Categories…** or find it in the [Command Palette](palette.md). The manager stays open while you browse. Right-click a tag or category in [Navigation](navigation.md) or on a [Details](details.md) chip to select it in the manager. A search or filter that hides the value is cleared.

Use **In this library** to change the dictionary, category tree or field definitions. **On assets** opens a plan before rewriting any files. Right-click a row or press **Shift+F10** for the same commands. **More** contains additional library actions. In safe mode or a read-only library you can browse values and counts. **Refresh** reads the library again.

## Tags

![Tags with direct counts and a synonym](images/manage-tags.png)

**Assets** counts active Assets that carry the tag directly. Different [spellings of one key](filters.md#tag-spellings) count once per Asset. **+K in Trash** counts deleted Assets separately. **Show Assets** searches the catalog including synonyms. Its count can be larger than the direct count. An Asset with both names counts once.

Use **Not in dictionary**, **Synonyms**, **Unused** or **Mixed spellings** to narrow the list. **Unused** means no active Assets. **Notes** lists synonyms, mixed spellings and unused dictionary entries.

- Type a new name in the search field and choose **Add Tag**. **Enter** only searches. Clear the filter if it hides a matching tag.
- **Add to Dictionary** keeps a tag available even when no Asset uses it. **Change Label…** changes how the library lists it. **Remove from Dictionary** removes the entry and its synonym links. The tag stays on the Assets.
- Select tags with **Ctrl** or **Shift**, choose a main tag and use **Link as Synonyms**. The count covers distinct Assets across the selection. Existing synonyms follow the tags. If a selected tag was a synonym of an unselected entry, that entry stays linked. **Remove Synonym…** removes one link.
- Choose **Replace…** and enter a different tag, or select several tags and choose **Replace with Main…**. Only Assets carrying source tags are included. Keeping the old tags as synonyms links them before writing. The links remain if some writes fail or you stop the job.
- Choose **Unify Spelling…** to pick a spelling or type your own. Only Assets with another spelling are included. To change a single spelling such as *pla* to *PLA*, type *PLA* in **Replace…**, choose **Review Changes…** and follow the **Unify Spelling** link. The dictionary stays unchanged.
- **Remove…** removes every spelling of the selected key from Assets. Synonyms with different keys stay on the Assets.

## Categories

![Category paths and branch counts](images/manage-categories.png)

**Here** counts assignments to the exact path. **With subcategories** counts each Asset once across the branch. The list includes paths found only on Assets.

**Add Category…** creates one level. Enter a **Name**. In **Inside**, search for an existing parent or use **Choose…** to select it in the tree. Choose **Top level** for a root category. A slash within a name is part of that name. Check the resulting path. **More Options** lets you set a label and sibling order.

**Label and Order…** can also register a path found on Assets. **Remove from Tree** removes just the library entry. Both actions leave Asset paths in place.

**Rename or Move…** changes paths on Assets, including child paths. Check the old and new paths and the branch count. A branch cannot move into itself or a descendant. An existing destination requires confirmation. Duplicate paths collapse into one. Moving *Sci-fi* leaves *Sci-fi old* alone. No files move on disk.

## Fields

![Field definitions and list options](images/manage-fields.png)

**Add Field…** creates a definition. For numbers, **Measures** and **Unit** offer suggestions and accept your own values. Unit codes are case-sensitive. Under **More Options**, choose where the field applies. The default is **Asset**. Plugin fields are view only.

Choose **List** for one choice or **List with several choices** for more than one. Enter a first option. **Add Option…** requires a non-empty label distinct from active labels. Case matters. Hover over an option to see its permanent code. Right-click the option or press **Shift+F10** and choose **Deprecate…** to retire it. Existing values stay in place. You cannot undo this action. Reusing a deprecated label creates a separate choice.

**Rename…** and option changes affect the library definition. **Update Definition…** offers to write it to Assets that already contain it. **Remove Definition…** deletes the library entry. Embedded definitions and values remain. **Clear Values…** removes Asset-level values and keeps the definition. Group and file values stay in place.

## Review file changes

Actions that rewrite ZIPs open the [bulk plan](bulk-edit.md#review-changes). Check the rewrite count, errors and skipped Assets before choosing **Change**, **Remove from** or **Clear on**. There is no undo. Drafts on affected Assets are handled first. Cancelling the plan leaves any drafts already written in place.

Assets in [Trash](trash.md) keep their old values. Keeping a synonym during replacement lets the new name find them after restoration. Multiple source tags run as successive jobs. After an interruption, review any remaining replacements again.
