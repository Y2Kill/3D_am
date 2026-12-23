# Filters

Use **Filters** beside the search box to show or hide the facet buttons. In a narrow window, look under **More**.

Choose **Tag**, **Format**, **Category** or **Source** and pick a value. Choose it once to include it (+), again to exclude it (−) and a third time to clear it. You can also remove a condition below the search box.

Use **Tab** to reach a button, **Space** to open its menu, the arrow keys to move and **Enter** to choose.

## State

Open **State** on the right, or **More → State** in a narrow window.

- **Files** shows the file health values found in the current search. The possible values are **OK**, **Warning**, **Corrupt**, **Missing** and **Unsupported**. Select several to match any of them.
- **Review → Needs review** finds Assets with a question mark on their card. Each Asset counts once, even if it has several [suggestions](details.md#suggestions). At zero you can still remove an active condition.

The two groups work together. For example, choose **Warning** and **Needs review** to find Assets that have both a file warning and a pending suggestion. The number beside **Needs review** reflects the selected file states. Each **Files** count reflects the review filter and ignores the other selections in **Files**.

## Tag spellings

**Tag** groups spellings such as **PLA**, **Pla** and **pla**. Each Asset counts once, even if it contains several spellings. The label comes from the Library dictionary or, without a dictionary entry, from the most common spelling on active Assets. If two spellings tie, the first in binary UTF-8 order wins.

Choose the label to filter by the underlying tag. The search also follows aliases and accepted synonyms. [Details](details.md#edit-details) shows the spelling saved in each Asset.
