# Firmware ESPMat

Firmware de la radio à matrice HUB75 de 64 × 32 pixels, avec un ESP32 classique de 4 Mio. Les mises à jour passent par le Wi-Fi de la maison et les [versions stables de ce dépôt](https://github.com/ouaguenouni/Firmware_ESPMat/releases).

## Mettre la radio à jour

1. Sur ton téléphone ou ton ordinateur connecté au même Wi-Fi, ouvre le panneau habituel de la matrice.
2. Choisis **Mise à jour**, puis **Rechercher une version sur GitHub**. La page affiche la version installée et la version disponible.
3. Si une nouvelle version est proposée, choisis **Afficher le code sur la matrice**. Recopie les six chiffres de l’écran et appuie sur **Installer**.
4. Laisse la radio alimentée. L’écran peut rester noir pendant le téléchargement. La page indique la progression puis la version installée après le redémarrage.

Tu peux aussi ajouter `/firmware` à l’adresse de la matrice. Les réglages Wi-Fi, les préférences et la rotation de l’écran sont conservés.

## Installer le mode Wi-Fi une première fois

Cette opération concerne une matrice déjà programmée avec l’ancien firmware ESPMat et connectée au Wi-Fi de la maison. Son ancienne table de partitions possède un seul emplacement pour le programme. Le programme d’installation sauvegarde les 4 Mio sur ton ordinateur puis crée un emplacement pour la radio et un autre pour la maintenance. La matrice télécharge ensuite la version stable depuis GitHub.

1. Télécharge **installation-usb.zip** depuis la [dernière version stable](https://github.com/ouaguenouni/Firmware_ESPMat/releases/latest) et décompresse-le.
2. Branche le câble USB de données de la carte et ferme le moniteur série. Ouvre un terminal dans le dossier décompressé. Avec Python 3.9 ou plus récent, sur macOS ou Linux, lance les commandes suivantes.

```sh
python3 -m venv .venv
.venv/bin/python -m pip install esptool==4.9.0
.venv/bin/python -m serial.tools.list_ports
.venv/bin/python installer_usb.py --port /dev/cu.usbserial-0001
```

Remplace le port d’exemple par celui affiché pour la carte. Sous Windows, utilise `.venv\Scripts\python.exe` et le port `COM` de la carte. Le programme conserve la sauvegarde dans `ESPMat-sauvegardes` sous ton dossier personnel. Cette sauvegarde contient les réglages Wi-Fi et doit rester sur ton ordinateur. La première installation peut prendre plusieurs minutes.

Si la matrice n’a pas encore accès à Internet, ajoute `--radio-par-usb` pour installer la radio du paquet pendant cette même opération. Les mises à jour suivantes se font depuis le panneau. Pour faire une nouvelle sauvegarde d’une carte modifiée, indique un nouveau chemin avec `--backup`.

## Publier la prochaine version

Dans ce dépôt, modifie le firmware puis le numéro `ESPMAT_VERSION` dans `include/FirmwareVersion.h`. Utilise le même numéro à trois composantes dans le tag. Pour publier par exemple la version **1.0.2**, après avoir validé les modifications dans Git, lance les commandes suivantes.

```sh
git push origin main
git tag v1.0.2
git push origin v1.0.2
```

Le workflow **Publier le firmware** compile la radio et le programme de maintenance, lance les tests et publie les trois fichiers ensemble dans une GitHub Release. Le panneau propose ensuite la nouvelle version. Chaque version publiée garde son propre tag et ses fichiers.

Pour vérifier une version en local, utilise la chaîne PlatformIO du projet.

```sh
pio run -e esp32dev -e updater
sh tools/test_live.sh
python3 tools/package_release.py --tag v1.0.1
python3 tests/update_release_test.py
```

Remplace le tag d’exemple par la version en cours. Construis une version publique sans clé YouTube locale. Les médias et l’interface sont embarqués dans le programme.

## En cas d’interruption

Si GitHub est inaccessible avant l’écriture, le programme de maintenance relance la radio existante. Une fois l’écriture commencée, il reste disponible dans sa propre partition et réessaie le téléchargement après le retour du réseau ou du courant. Laisse la matrice sur son Wi-Fi habituel et consulte `/firmware` pour suivre la reprise. La radio redémarre après vérification du modèle, de la version, de la taille, de l’empreinte SHA-256 et du format ESP32. Le programme de maintenance lui-même se réinstalle par USB.

La musique de démonstration *Summer Park* de Scribe est sous CC0. Les décors Kenney et le décodeur GIF sont accompagnés de leurs notices. [Summer Park](https://opengameart.org/content/summer-park-8bit-tune-loop) · [Décors](media/kenney-streets/PROVENANCE.md) · [Décodeur GIF](web/vendor/README.md)
