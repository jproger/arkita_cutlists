# Arkita Cutlists

## Français

Arkita Cutlists est une extension native Windows pour Arkita. Elle produit une fiche de débit à partir du modèle ouvert, avec la désignation, la quantité, les dimensions finies en millimètres et le matériau du modèle.

1. Chargez la DLL depuis **Extensions → Charger une extension…** dans une version d’Arkita qui fournit le SDK natif v1 avec `inspect_model`. Arkita exige une DLL signée par un éditeur approuvé sous Windows.
2. Revenez à la racine du modèle. Sélectionnez les meubles à traiter, ou laissez la sélection vide pour traiter le modèle entier.
3. Lancez **Extensions → Arkita Cutlists → Générer la fiche de débit…**, examinez les pièces à vérifier et choisissez **Exporter le CSV…**.

Modélisez chaque panneau comme un groupe ou une occurrence de composant. Cette version reconnaît les solides rectangulaires fermés dont les faces suivent les axes de leur définition. Elle compose les transformations imbriquées et mesure les trois dimensions après mise à l’échelle. L’épaisseur doit faire au plus la moitié de la largeur. La longueur désigne le plus grand côté, indépendamment du fil. Les dimensions sont arrondies à 0,01 mm. Les occurrences d’une même définition, de même désignation et de même matériau sont regroupées par dimensions arrondies. La dernière colonne contient leurs chemins d’identifiants depuis la racine, sous forme de tableau JSON.

Une géométrie directe mêlant plusieurs pièces, un panneau percé, une définition dynamique ou un matériau incohérent déclenche un signalement dans l’aperçu. Vérifiez aussi les lignes dont le matériau est vide. Les occurrences masquées ou associées à une étiquette masquée sont ignorées. La langue d’Arkita détermine les libellés et les conventions du CSV. Le français utilise le point-virgule et la virgule décimale. Le CSV est encodé en UTF-8 avec BOM pour Excel. Si les paramètres régionaux d’Excel diffèrent, choisissez le délimiteur lors de l’import.

## English

Arkita Cutlists is a native Windows extension for Arkita. It generates a cut list from the open model with the designation, quantity, finished dimensions in millimetres and model material.

1. Load the DLL from **Extensions → Load an extension…** in an Arkita build that provides the native v1 SDK with `inspect_model`. Arkita requires a DLL signed by a trusted publisher on Windows.
2. Return to the model root. Select the pieces of furniture to process, or clear the selection to cover the full model.
3. Choose **Extensions → Arkita Cutlists → Generate cut list…**, review the flagged items and select **Export CSV…**.

Model each panel as a group or a component occurrence. This version recognises closed rectangular solids with faces aligned to their definition axes. It composes nested transforms and measures all three dimensions after scaling. Thickness must be at most half the width. Length denotes the longest side regardless of grain. Dimensions are rounded to 0.01 mm. Occurrences with the same definition, designation and material are grouped by their rounded dimensions. The last column stores their root-relative occurrence ID paths as a JSON array.

Direct geometry containing multiple parts, panels with holes, dynamic definitions and inconsistent materials are flagged in the preview. Review rows with a blank material as well. Hidden occurrences and those on hidden tags are skipped. The Arkita language determines the labels and CSV conventions. English uses a comma delimiter and decimal point. The CSV uses UTF-8 with a BOM for Excel. If Excel uses different regional settings, select the delimiter during import.

## Compilation / Build

Utilisez une invite Visual Studio x64, Qt 6.12 pour MSVC et l’en-tête du SDK natif Arkita. Use an x64 Visual Studio prompt, Qt 6.12 for MSVC and the Arkita native SDK header.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="C:/path/to/qt" -DARKITA_SDK_DIR="C:/path/to/Arkita/App/src/extensions"
cmake --build build
```

La sortie est `build/ArkitaCutlists.dll`. Pour compiler le test d’intégration, ajoutez `-DARKITA_HOST_APP="C:/path/to/Arkita/App"` et `-DARKITA_HOST_BUILD="C:/path/to/Arkita/App/build/release"` à la configuration. Les cibles hôtes `NativeUnits`, `NativeGeometryMath` et `ArkitaManifold` suffisent. Utilisez le build Release des sources hôtes correspondantes. Lancez `ctest --test-dir build --output-on-failure`. Seul ce banc de test autorise la DLL locale en tant que fixture.

The output is `build/ArkitaCutlists.dll`. To compile the integration test, add `-DARKITA_HOST_APP="C:/path/to/Arkita/App"` and `-DARKITA_HOST_BUILD="C:/path/to/Arkita/App/build/release"` at configure time. The integration test needs the Release builds of `NativeUnits`, `NativeGeometryMath` and `ArkitaManifold` from the matching host sources. Run `ctest --test-dir build --output-on-failure`. The test harness alone allows the local DLL as a fixture.
