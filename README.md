# Arkita Cutlists

## Français

Cette préversion d’Arkita Cutlists est un exécutable Windows autonome. Elle lit un modèle Arkita enregistré et produit une fiche de débit avec la désignation, la quantité, les dimensions finies en millimètres et le matériau du modèle.

1. Lancez **ArkitaCutlists.exe** et choisissez un fichier **.arkt** enregistré.
2. Examinez l’aperçu et les pièces à vérifier.
3. Choisissez **Exporter le CSV…**.

Modélisez chaque panneau comme un groupe ou une occurrence de composant. Cette version reconnaît les solides rectangulaires fermés dont les faces suivent les axes de leur définition. L’épaisseur doit faire au plus la moitié de la largeur. La longueur désigne le plus grand côté, indépendamment du fil. Les dimensions tiennent compte des transformations imbriquées et sont arrondies à 0,01 mm. La dernière colonne contient les chemins d’identifiants des occurrences depuis la racine.

Une géométrie mêlant plusieurs pièces, un panneau percé, une définition dynamique ou un matériau incohérent déclenche un signalement. Vérifiez aussi les lignes dont le matériau est vide. Les occurrences masquées ou associées à une étiquette masquée sont ignorées. La langue de Windows détermine les libellés et les conventions du CSV, avec `--lang fr` ou `--lang en` pour la choisir explicitement. Le français utilise le point-virgule et la virgule décimale. Le CSV est encodé en UTF-8 avec BOM pour Excel.

Le lecteur prend en charge les documents `.arkt` au format `0.1.0`, schéma `1.0.0`, en JSON natif ou dans le conteneur compressé `ARKT` v1, jusqu’à 64 Mio après décompression. L’EXE autonome travaille sur le fichier enregistré. Son raccord à la version EXE d’Arkita attend le contrat de lancement et d’accès au modèle actif.

## English

This Arkita Cutlists preview is a standalone Windows executable. It reads a saved Arkita model and generates a cut list with the designation, quantity, finished dimensions in millimetres and model material.

1. Launch **ArkitaCutlists.exe** and choose a saved **.arkt** file.
2. Review the preview and flagged items.
3. Choose **Export CSV…**.

Model each panel as a group or a component occurrence. This version recognises closed rectangular solids with faces aligned to their definition axes. Thickness must be at most half the width. Length denotes the longest side regardless of grain. Dimensions include nested occurrence transforms and are rounded to 0.01 mm. The last column contains the root-relative occurrence ID paths.

Multiple parts in one geometry collection, panels with holes, dynamic definitions and inconsistent materials are flagged. Review rows with a blank material as well. Hidden occurrences and those on hidden tags are skipped. The Windows language determines the labels and CSV conventions. Use `--lang fr` or `--lang en` to choose explicitly. English uses a comma delimiter and decimal point. The CSV uses UTF-8 with a BOM for Excel.

The reader supports `.arkt` format `0.1.0`, schema `1.0.0`, as native JSON or an `ARKT` v1 compressed container, up to 64 MiB after decompression. The standalone EXE works from the saved file. Connecting it to Arkita's EXE extension system requires the launch and active-model access contract.

## Interface provisoire / Temporary interface

```powershell
.\ArkitaCutlists.exe "C:\path\cabinet.arkt" --lang fr
.\ArkitaCutlists.exe "C:\path\cabinet.arkt" --lang en --csv "C:\path\cut-list.csv"
```

Sans chemin, l’EXE ouvre un sélecteur. `--entity ID` limite le rapport à une occurrence racine et peut être répété. `--csv` exporte directement et écrit les avertissements sur la sortie d’erreur. Le code de sortie vaut `0` après un export réussi et `1` si l’export a échoué.

Without a path the EXE opens a picker. `--entity ID` limits the report to a root occurrence and can be repeated. `--csv` exports directly and writes warnings to standard error. The exit code is `0` after a successful export and `1` if export failed.

## Compilation / Build

Utilisez une invite Visual Studio x64 et Qt 6.12 pour MSVC. Use an x64 Visual Studio prompt and Qt 6.12 for MSVC.

```powershell
cmake -S . -B build/exe -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="C:/path/to/qt"
cmake --build build/exe
ctest --test-dir build/exe --output-on-failure
windeployqt --release build/exe/ArkitaCutlists.exe
```

Le test utilise `tests/fixtures/cabinet.arkt`, un meuble enregistré à l’aide du gestionnaire de documents d’Arkita. Il vérifie l’aperçu FR/EN, le lancement de l’EXE, les CSV, l’exclusion d’une pièce bicolore et le rejet d’un fichier tronqué.

The test uses `tests/fixtures/cabinet.arkt`, a cabinet saved with Arkita's document manager. It checks the French and English previews, the EXE invocation, CSV exports, exclusion of a two-material part and rejection of a truncated file.
