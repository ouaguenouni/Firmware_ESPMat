# Développer Radio Acacias

Ce dépôt contient le firmware de la radio, sa maintenance Wi-Fi et les deux interfaces qui les accompagnent. Pour préparer un poste Linux ou macOS, suivre la section « Compiler et tester depuis un clone » du [README](README.md). Un ordinateur suffit pour concevoir un cadran, produire ses vignettes, compiler les deux images et tester le protocole du téléphone.

## Où intervenir

| Modification | Points d’entrée |
| --- | --- |
| Démarrage, routes HTTP locales, bouton BOOT, orientation et luminosité | [src/box/main.cpp](src/box/main.cpp), [brochage HUB75](include/PanelHardware.h) |
| Sélection du cadran, rafraîchissement et priorité entre courrier, Spotify et bus | [src/box/BoxDial.cpp](src/box/BoxDial.cpp), [include/BoxThemes.h](include/BoxThemes.h) |
| Horaires C1 et 11, arrêts, traitement des données périmées | [src/StopData.cpp](src/StopData.cpp), [include/StopData.h](include/StopData.h), [include/bus_routes.h](include/bus_routes.h) |
| Pixel art, horloge et compte à rebours | [moteur rétro](include/RetroDisplay.h), [scène de l’abribus](include/NightBus.h), [texte et couleurs](include/Display.h) |
| Disque Microsillon et musique en cours | [src/SpotifyDisplay.cpp](src/SpotifyDisplay.cpp), [état de lecture](include/SpotifyPlayback.h) |
| Télécommande servie par la boîte et icône iPhone | [web/box.html](web/box.html), [web/radio.mobileconfig.in](web/radio.mobileconfig.in), [web/radio.webmanifest](web/radio.webmanifest) |
| Association locale, lettres, accusés et réponses | [src/RemoteMessages.cpp](src/RemoteMessages.cpp), [src/box/BoxMail.cpp](src/box/BoxMail.cpp), [format des lettres](include/LetterWire.h), [association](include/MessagePairing.h) |
| Application HTTPS du téléphone et client terminal | [docs/phone.mjs](docs/phone.mjs), [docs/phone-inbox.mjs](docs/phone-inbox.mjs), [tools/matrice.mjs](tools/matrice.mjs) |
| Mise à jour et mire | [page locale](web/firmware.html), [préparation côté radio](src/FirmwareUpdate.cpp), [programme de maintenance](src/updater/main.cpp), [téléchargement et écriture](src/UpdateMaintenance.cpp) |

## Dessiner un cadran

1. Travailler à la résolution native de **64 × 32 pixels**. Pour un cadran de bus, réserver un emplacement lisible à l’heure et à chacune des lignes C1 et 11. L’heure locale et les deux prochains départs arrivent dans `BoxThemes::paint`. Un départ inconnu a une valeur négative. Essayer aussi un départ imminent, une ligne sans données et une heure non synchronisée.
2. Pour modifier un décor existant, éditer les sources indiquées ci-dessous. Les ressources générées sont suivies par Git pour que la compilation ordinaire fonctionne dès le clone. L’atelier graphique utilise FFmpeg pour les planches rétro et les paquets Python `pillow numpy scipy` pour reconstruire tous les décors.
3. Pour ajouter un cadran, ajouter son entrée à la fin de `BoxThemes::Theme`, juste avant `count`, son identifiant dans `ids` et son rendu dans `paint`. La NVS conserve l’index sous la clé `boxDial` et la télécommande utilise l’identifiant texte. Garder leur correspondance pour les boîtes déjà configurées.
4. Ajouter la carte dans `web/box.html`, enregistrer l’identifiant dans la sélection JavaScript et adapter les positions CSS de la planche. Si le nouveau décor utilise un fichier embarqué, le déclarer dans [platformio.ini](platformio.ini). Puis lancer `python3 tools/build_box_art.py` et inspecter les vignettes dans [media/box-themes.png](media/box-themes.png). Elles sont dessinées par le même moteur C++ que la matrice.
5. Étendre le test du cadran et celui de la télécommande pour le nouvel identifiant. Conserver les appels réseau dans le travailleur de `BoxDial::network`. La boucle de dessin se rafraîchit toutes les 125 ms et utilise le dernier état disponible.

| Ressource | Sources à modifier | Commande depuis la racine |
| --- | --- | --- |
| Motel Azur, Orbite 61 et Microsillon | Planches PNG de poses de 64 × 32, palettes, durées et motifs animés dans [media/retro-art](media/retro-art) | `node tools/build_retro_art.mjs` → `media/retro-radio.bin` |
| Polices des cadrans et du disque | [web/display.json](web/display.json), [media/microsillon-font.json](media/microsillon-font.json) | `python3 tools/build_display.py` → tables C++ et JavaScript. Régénérer aussi l’atlas rétro si les lettres fixes C1 ou 11 changent. |
| Abribus d’Acacias | [générateur de la scène](tools/build_night_bus.py), [modèles et licence Kenney Cube Pets](media/cube-pets) | `python3 tools/build_night_bus.py` → `media/dernier11.bin`. L’option `--gif aperçu.gif` produit un aperçu animé. |
| Col des neiges | [composition des décors](tools/build_street_designs.py), [tuiles et crédits](media/kenney-streets/PROVENANCE.md) | `python3 tools/build_street_designs.py` puis `python3 tools/build_box_art.py` → décor alpin embarqué et vignettes |
| Mire de maintenance | [tracé de la mire](tools/build_standby.py), [rendu de la progression](include/StandbyCard.h) | `python3 tools/build_standby.py` → en-têtes de la mire et `media/standby.png` |

## Vérifier les deux programmes

```sh
pio run -e esp32dev -e updater
python3 tools/package_release.py
npm test
```

Le paquet local prend sa version dans [include/FirmwareVersion.h](include/FirmwareVersion.h). `npm test` exécute les tests du rendu C++ et de sa référence JavaScript, de la télécommande, des échanges de courrier entre ESP32 simulé et navigateur, puis de la distribution USB et Wi-Fi. Les tests de distribution lisent les images compilées et le manifeste de `dist/`. [Suite hôte](tools/test_live.sh) · [Tests de distribution](tests/update_release_test.py)

Deux comportements comptent pour les mises à jour d’une boîte en service.

- La radio lit les choix d’écran et les associations existantes au démarrage. Une évolution de stockage doit continuer à lire les anciennes données ou les migrer. La télécommande locale permet l’association avec le code affiché sur la matrice, puis le téléphone utilise son association à distance. L’accueil public de l’application reste discret avant l’association. [Association côté boîte](src/RemoteMessages.cpp) · [Accueil du téléphone](docs/index.html)
- Le courrier a une échéance maximale d’une heure. Le sujet s’affiche sur le panneau, la lettre complète se lit depuis la télécommande locale et le téléphone présente les accusés ou la réponse. Un changement du format touche les deux implémentations et le test d’interopérabilité. [Format C++](include/LetterWire.h) · [Format JavaScript](docs/message-crypto.mjs) · [Suivi sur le téléphone](docs/courrier.mjs) · [Test de bout en bout](tests/courrier_test.mjs)

## Publier une mise à jour Wi-Fi

1. Pour une nouvelle version, modifier `ESPMAT_VERSION` dans `include/FirmwareVersion.h`. Si le programme de maintenance doit être remplacé sur les boîtes existantes, augmenter également `ESPMAT_RECOVERY_ID`. Recompiler les deux environnements, lancer `python3 tools/package_release.py --tag vX.Y.Z` avec la version choisie, puis `npm test`.
2. Le firmware est destiné à la cible `espmat-hub75-64x32-ota1`. La radio occupe `ota_0` à `0x10000` (capacité `0x2b0000`) et la maintenance `ota_1` à `0x2c0000` (capacité `0x130000`). Les deux images partagent la même table. Le conditionnement vérifie les marqueurs, les tailles, les empreintes SHA-256 et la table. La reprise Wi-Fi vérifie le début et la fin de la plage reçue avant de poursuivre l’écriture. [Partitions](partitions.csv) · [Contrôles OTA](include/MaintenancePlan.h) · [Conditionnement](tools/package_release.py)
3. Une fois le commit destiné à la publication intégré dans `main`, créer le tag correspondant sur ce commit (`git tag -a vX.Y.Z -m "Radio Acacias vX.Y.Z"`), puis le publier (`git push origin refs/tags/vX.Y.Z`). Le workflow GitHub construit et teste le tag. Il publie ensemble `manifest.json`, `firmware.bin`, `updater.bin`, `installation-usb.zip` et `matrice.mjs`. Une correction après publication reçoit un nouveau numéro de version. [Workflow de publication](.github/workflows/release.yml)
4. Sur une boîte de test, ouvrir `/firmware`, lancer la recherche et saisir le code affiché sur le panneau. Après redémarrage, `GET /api/firmware` doit indiquer `mode: radio` et la version attendue. Pour l’ancienne table à une seule partition applicative, le script USB sauvegarde la flash et vérifie la table avant de la modifier. Conserver les sauvegardes, clés d’association et jetons Spotify hors du dépôt. [Installation USB](tools/installer_usb.py)

L’application du téléphone est publiée séparément depuis le contenu de `docs/`. Lorsqu’une modification de cette application doit être déployée sur son origine HTTPS existante, intégrer les sources dans `main`, puis utiliser `git subtree push --prefix=docs origin gh-pages`. Conserver cette origine pour que les navigateurs retrouvent leurs associations.
