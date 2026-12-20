# Типы файлов · реестр 1

Реестр задаёт распознавание при импорте и порядок форматов каталога (T-091). Формат [манифеста 1.0](container_manifest_v1.md#L201) оставляет словарь открытым. Записанные ID могут отсутствовать в реестре.

## Расширения и классы

Каждый ID служит также расширением. Дополнительные варианты в таблице исчерпывают список синонимов версии 1. Учитывается суффикс после последней точки последнего компонента исходного имени. Сравнение без учёта регистра ASCII. Пустая основа и пустой суффикс не дают типа.

| Класс по порядку показа | Канонические ID | Дополнительные варианты |
|---|---|---|
| mesh | `3mf`, `blend`, `fbx`, `obj`, `ply`, `stl` | [blend1 → blend](https://docs.blender.org/manual/en/latest/troubleshooting/recover.html) |
| cad | `step` | [stp → step](https://thangs.com/resources/help-center) |
| slicer | `chitubox`, `ctb`, `gcode`, `lys`, `lyt` | — |
| image | `bmp`, `gif`, `jpeg`, `png`, `tiff`, `webp` | [jpg и jpe → jpeg, tif → tiff](https://github.com/apple/cups/blob/master/conf/mime.types) |
| video | `mp4` | — |
| doc | `pdf`, `txt` | — |
| other | `mtl`, `url` | — |

Класс определяет только порядок показа. Критерии выборочного экспорта заданы [отдельно](export.md#export-v2).

## Распознавание при создании ассета

Для файла на диске и записи ZIP используются первые 64 КиБ несжатых данных или весь файл, если он короче, и полный размер. Образец берётся при подсчёте хеша. Отдельного чтения нет. Проверки ниже идут по порядку до первого совпадения. Смещения даны от начала файла. Проверка сигнатуры не гарантирует целостность файла.

| ID | Признак | Источник |
|---|---|---|
| png | `89 50 4E 47 0D 0A 1A 0A` | [WHATWG](https://mimesniff.spec.whatwg.org/#matching-an-image-type-pattern) |
| jpeg | `FF D8 FF` | [WHATWG](https://mimesniff.spec.whatwg.org/#matching-an-image-type-pattern) |
| gif | `GIF87a` или `GIF89a` | [WHATWG](https://mimesniff.spec.whatwg.org/#matching-an-image-type-pattern) |
| webp | `RIFF`, четыре произвольных байта, `WEBP` | [WebP RIFF](https://developers.google.com/speed/webp/docs/riff_container) |
| pdf | `%PDF-` | [WHATWG](https://mimesniff.spec.whatwg.org/) |
| blend | `BLENDER` | [Blender](https://github.com/blender/blender/blob/main/source/blender/blenloader_core/BLO_core_blend_header.hh) |
| mp4 | Образец от 12 байт. Первое uint32 BE задаёт длину блока, кратную четырём и не больше образца. На смещении 4 требуется `ftyp`. Префикс `mp4` должен быть у основного бренда на смещении 8 либо у совместимого внутри блока со смещения 16 с шагом 4. Поле версии пропускается. Сами по себе `avif` и `heic` совпадения не дают. | [WHATWG §6.2.1](https://mimesniff.spec.whatwg.org/#signature-for-mp4), [MP4RA](https://mp4ra.org/registered-types/brands) |
| ctb | Первое uint32 LE равно `0x12FD0086`, `0x12FD0106` или `0xFF220810` | [UVtools](https://github.com/sn4k3/UVtools/blob/master/UVtools.Core/FileFormats/ChituboxFile.cs#L32-L64) |
| stl | Двоичный, включая заголовок с `solid`. Доступны 84 байта, размер равен 84 + 50 × N, N — uint32 LE на смещении 80. | [Library of Congress](https://www.loc.gov/preservation/digital/formats/fdd/fdd000505.shtml) |
| stl | ASCII, начало `solid` и подстрока `facet` в образце без учёта регистра ASCII для подстроки | [Library of Congress](https://www.loc.gov/preservation/digital/formats/fdd/fdd000506.shtml) |

Отдельное правило для [3MF](https://github.com/3MFConsortium/spec_core/blob/master/3MF%20Core%20Specification.md) использует подтверждение при скане. Проверяется связь OPC с существующей частью модели, резервный признак — часть `3D/3dmodel.model`. Подтверждённый пакет даёт `3mf` по сигнатуре без повторного открытия. Обычного заголовка ZIP недостаточно.

- Записи 7z и RAR, включая все уровни вложенности и архивы без solid, получают тип только по расширению. Это правило имеет приоритет и для подтверждённого 3MF внутри таких архивов.
- В остальных случаях совпадение по сигнатуре даёт `by: signature`. Если расширение указывает на другой известный ID, в `candidates[].warnings[]` результата добавляется `file_type_mismatch` с `message_id = am.import.run.file_type_mismatch`, `file_id`, `extension_id`, `signature_id`. Импорт продолжается.
- При отсутствии совпадения известное расширение даёт `by: extension`. В том числе [проекты CHITUBOX](https://docs.chitubox.com/en-US/chitubox-basic/latest/introduction) и [сцены Lychee](https://support.mango3d.io/support/solutions/articles/79000151876-lys-and-lyt-scene-files-what-s-the-difference-) не имеют собственных сигнатур в реестре 1. При отсутствии обоих признаков поле пропускается.
- Импорт не назначает `by: user`. Готовый ZIP-ассет переносится с исходным манифестом.

## Каталог и существующие библиотеки

Вариант Б сохраняет записанный `files[].type.id` любого файла. Лишь если поля `type` нет и `storage_path` начинается с `content/`, индекс выводит ID по расширению этого пути. Файлы без типа в `generated/` и `extensions/` не участвуют. В `files.type_id` остаётся только записанный ID.

В `assets.formats` каждый точный ID встречается один раз. Порядок — по классу из таблицы, затем по ID в байтовом порядке. Записанные синонимы сохраняют написание и класс канонического ID, поэтому `jpg` и `jpeg` могут быть разными значениями фасета. Для старых ID действуют классы mesh у `mesh.*`, `project.blend`, `project.3mf`, image у `image.*`, slicer у `slice.*`, doc у `doc.*`. Прочие неизвестные ID относятся к other. Множество ID в `asset_formats` совпадает с массивом. Происхождение выведенного значения отдельно не хранится.

При первом открытии исправного индекса v4 на запись отсутствие или отставание ключа `file_types_version` в `meta` вызывает пересчёт из `assets.manifest_json` в одной транзакции. ZIP при этом не читаются. При изменении выдачи поколение индекса увеличивается один раз. Полная перестройка устанавливает версию в своей транзакции. Читатель видит имеющуюся проекцию. Более новая версия не понижается при открытии.

Старый писатель v4 может впоследствии обновить отдельные строки по прежним правилам без сброса ключа. Для восстановления согласованности выполните `am library rebuild` текущей версией программы.
