# Search

The funnel beside **Filters** also appears on **Build Query…** in the Search menu. Use the grid and table buttons to switch between **Cards** and **Table**.

Choose [All Libraries](libraries.md#search-across-libraries) to include other connected libraries.

Press **Ctrl+F** and type a word from a title, Tag or file name. Results update as you type. Press **Enter** to run the search immediately.

- `red gear` requires both words.
- `tag:blue OR tag:red` accepts either Tag.
- `tag:pla` matches PLA, Pla and pla, plus dictionary aliases and accepted synonyms. Tag searches ignore extra whitespace. [Tag filters](filters.md#tag-spellings) group spellings together.
- `gear -format:obj` excludes OBJ files.
- `red AND gear` equals `red gear`, and `gear NOT format:obj` equals `gear -format:obj`. Write AND, OR and NOT in capitals. Lowercase forms are ordinary words. To find the word itself, use quotes: `"NOT"`.
- `attention:marked` finds Assets with a [personal flag](catalog.md#mark-for-attention). Use `-attention:marked` to exclude them. Search ignores note text.
- `review:pending OR attention:marked` matches either condition. Use `review:pending attention:marked` to require both.
- `review:pending` finds Assets with open suggestions. Use `-review:pending` to exclude them. Type `rev` to see the field and `review:` to see the value.
- `health:warn review:pending` combines the two groups in [State](filters.md#state). Use `in:trash review:pending` to check Trash.

Remove a condition with its button below the search box. If the query has an error, correct it before using the displayed results.

Use [Filters](filters.md) to narrow the list or [Build query](builder.md) for nested conditions. After the search runs, choose **Save Search…** beside the conditions or under **More**. This button appears for search terms and filters, including a Trash search. Wait for the search text to be checked. **Search → Save Search…** also stores the query in the Library. Find it under **Saved searches** in [Navigation](navigation.md).

## Change a saved search

Select it in [Navigation](navigation.md). Use **Copy Query** to keep a copy of the expression before changing it. **Rename Saved Search…** selects the current name. A matching name shows a warning, but you can still save it. **Update Saved Search** replaces the stored conditions. **Delete Saved Search…** removes the saved search after confirmation. The Assets in the results remain in the library.

If the format list is out of date, choose **Library → Update Format Data** when the library is writable. Wait for the format counts to refresh before filtering again.
