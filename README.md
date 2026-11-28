# Firmware ESPMat

Firmware de la radio à matrice HUB75 de 64 × 32 pixels, avec un ESP32 classique de 4 Mio. Les mises à jour passent par le Wi-Fi de la maison et les [versions stables de ce dépôt](https://github.com/ouaguenouni/Firmware_ESPMat/releases).

## Mettre la radio à jour

1. Sur ton téléphone ou ton ordinateur connecté au même Wi-Fi, ouvre le panneau habituel de la matrice.
2. Choisis **Mise à jour**, puis **Rechercher une version sur GitHub**. La page affiche la version installée et la version disponible.
3. Si une nouvelle version est proposée, choisis **Afficher le code sur la matrice**. Recopie les six chiffres de l’écran et appuie sur **Installer**.
4. Laisse la radio alimentée. L’écran peut rester noir pendant le téléchargement. La page indique la progression puis la version installée après le redémarrage.

Tu peux aussi ajouter `/firmware` à l’adresse de la matrice. Les réglages Wi-Fi, les préférences et la rotation de l’écran sont conservés.

## Cadrans rétro et lecture Spotify

Sur le même Wi-Fi, ouvre **Cadrans rétro** dans le panneau de la matrice, ou ajoute `/radio` à son adresse. Choisis **Motel Azur** ou **Orbite 61** pour afficher l’heure de Paris et les décomptes de la C1 à Glaïeuls et du 11 à Acacias. Deux tirets de chaque côté du séparateur indiquent une attente inconnue.

Dans **Microsillon · Spotify**, saisis le **Client ID public** de ton application Spotify. Le même navigateur peut reprendre celui du contrôleur Musique si tu utilises la même adresse pour la matrice. Dans les réglages de l’application Spotify, active **Web API** et autorise exactement le retour `http://127.0.0.1:43819/callback`. Le compte propriétaire d’une application en mode développement doit être Premium. [Réglages Spotify](https://developer.spotify.com/dashboard) · [Mode développement](https://developer.spotify.com/documentation/web-api/concepts/quota-modes)

Choisis **Associer mon compte Spotify**, accepte la lecture du morceau en cours chez Spotify, puis colle l’adresse de retour complète dans le panneau. Si tu fais l’association depuis un ordinateur, le petit serveur local `python3 tools/spotify_remote.py` peut transmettre ce retour automatiquement. L’étape manuelle fonctionne aussi depuis le téléphone, même si l’onglet de retour affiche une erreur de connexion.

Une fois associé, l’ESP32 consulte Spotify lui-même, environ toutes les huit secondes lorsque le Wi-Fi est disponible. Pendant un morceau de ton compte, **Microsillon** affiche le titre, l’artiste et la progression. La pause ou l’arrêt ramène le cadran précédent. Le son continue sur le lecteur Spotify choisi. Une panne du service fait revenir les bus après au plus trente secondes de données périmées. **Dissocier mon compte** efface l’autorisation mémorisée sur cette radio. [Lecture en cours](https://developer.spotify.com/documentation/web-api/reference/get-the-users-currently-playing-track)

## Envoyer un message depuis Internet

À partir de **v1.2.0**, ton téléphone ou ton ordinateur peut envoyer du texte chiffré au cadran depuis un autre Wi-Fi ou un partage de connexion 4G. La radio se connecte en HTTPS au relais public ntfy.sh. Le relais voit un identifiant aléatoire et l’heure de l’envoi. Seuls la radio et l’appareil associé possèdent la clé du texte. [API du relais](https://docs.ntfy.sh/subscribe/api/)

### Depuis un téléphone Android

Ouvre [Radio Acacias · Messages](https://ouaguenouni.com/Firmware_ESPMat/) dans Chrome. Une première fois, sur le Wi-Fi de la matrice, indique son adresse locale et touche **Ouvrir la matrice**. Le bouton **Associer cet ordinateur** du firmware v1.2.0 accepte la clé du téléphone préremplie. Copie la clé publique renvoyée dans l’onglet de messagerie. Compare le repère affiché avec celui de l’écran physique, saisis les six chiffres dans l’onglet de la matrice, puis confirme dans la messagerie.

Depuis la 4G ou un autre Wi-Fi, écris ton texte, choisis la durée et touche **Envoyer à la matrice**. Dans le menu de Chrome, **Ajouter à l’écran d’accueil** permet de retrouver la messagerie. Utilise le même navigateur en mode normal. Effacer ses données demande une nouvelle association. La matrice accepte un appareil émetteur à la fois.

La messagerie est hébergée sur GitHub Pages. Pour la republier après une modification de `docs/` enregistrée dans Git, lance `git subtree push --prefix=docs origin gh-pages`.

### Depuis un ordinateur

Sur l’ordinateur, utilise Node.js 20 ou plus récent. La commande est fournie dans le dépôt sous `./tools/matrice.mjs` et dans les [fichiers de la version](https://github.com/ouaguenouni/Firmware_ESPMat/releases/latest). Tu peux lancer directement `./tools/matrice.mjs` à la place de `matrice`. Si `~/.local/bin` figure dans ton PATH, la commande suivante crée le raccourci depuis le dossier du dépôt.

```sh
mkdir -p ~/.local/bin
ln -s "$PWD/tools/matrice.mjs" ~/.local/bin/matrice
```

1. Une fois à la maison, lance `matrice associer http://ADRESSE-DE-LA-MATRICE`. Compare le repère affiché dans le terminal à celui de la matrice, puis saisis dans le terminal les six chiffres de l’écran.
2. Si seul le téléphone accède à la matrice, lance `matrice cle --lien http://ADRESSE-DE-LA-MATRICE` et ouvre le lien sur le téléphone. Touche **Associer cet ordinateur**. Copie la clé publique de la matrice dans `matrice lier CLE-DE-LA-MATRICE` sur l’ordinateur, compare les repères et valide les six chiffres sur le téléphone.
3. Depuis n’importe quelle connexion Internet, lance `matrice "À table !"` pour un affichage de 20 secondes. Avec `matrice --duree 30 "J’arrive dans cinq minutes"`, l’affichage dure 30 secondes. La durée peut aller de 5 à 120 secondes. Les messages longs sont répartis sur plusieurs pages.

La matrice consulte sa boîte environ toutes les 16 secondes quand le Wi-Fi est disponible. Si plusieurs messages arrivent ensemble, le plus récent prend la place. Une interruption de plus de deux minutes rend le message trop ancien. Le mode haut-parleur Bluetooth réserve la radio réseau et suspend la relève. Les cadrans actifs, y compris Spotify, reprennent après l’affichage.

La clé dédiée P-256, compatible avec OpenSSH, reste dans `~/.config/espmat/ordinateur.pem`. L’échange ECDH et HKDF-SHA256 donnent une clé AES-256-GCM différente pour chaque association. La matrice mémorise le dernier horodatage accepté pour écarter les renvois, même après un redémarrage. Pour révoquer l’accès, ouvre **Messages à distance** sur `/radio`, choisis **Retirer l’ordinateur associé** et confirme sur place.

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
