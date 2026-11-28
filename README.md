# Radio Acacias · Firmware ESPMat

Radio Acacias affiche l’heure de Paris et les prochains départs de la C1 à Glaïeuls et du 11 à Acacias, sur une matrice LED HUB75 de 64 × 32 pixels. Un ESP32 classique de 4 Mio pilote l’écran, sert la télécommande sur le Wi-Fi et télécharge ses mises à jour depuis GitHub. [Compiler et tester](#compiler-et-tester-depuis-un-clone) · [Guide de développement](AGENTS.md) · [Versions du firmware](https://github.com/ouaguenouni/Firmware_ESPMat/releases)

## Utiliser la boîte

Depuis le même Wi-Fi, ouvre l’adresse de la boîte dans un navigateur. Les chemins `/` et `/radio` ouvrent les cadrans. Si son adresse IP change, son nom local a la forme `matrix-XXXXXX.local`. La liste des appareils connectés du routeur permet aussi de retrouver son IP.

| Depuis la télécommande | Action |
| --- | --- |
| Accueil | Choisir **Motel Azur**, **Orbite 61**, **Col des neiges** ou **Abribus d’Acacias**. |
| ⚙ Réglages → Écran | Éteindre ou rallumer la matrice, régler la luminosité ou retourner l’affichage de 180°. |
| ⚙ Réglages → Télécommande sur iPhone | Dans Safari, déplier **Télécharger l’icône de cette boîte**, toucher **Télécharger pour iPhone**, puis **Réglages iOS → Profil téléchargé → Installer**. L’icône ouvre la boîte sur son Wi-Fi. |
| ⚙ Réglages → Microsillon · Spotify | Associer le compte. La lecture d’un morceau fait apparaître le disque, le titre, l’artiste et la progression. La pause ramène le cadran choisi. |
| ⚙ Réglages → Wi-Fi | Changer le réseau de la boîte. Une pression d’environ trois secondes sur le bouton BOOT ouvre aussi le point d’accès de configuration. |

L’état de l’écran est conservé au redémarrage. La télécommande reste accessible quand la matrice est éteinte. Les écrans d’association, de configuration Wi-Fi et de maintenance peuvent rallumer temporairement la matrice.

Pour Spotify, entre le **Client ID public** d’une application Web API et déclare exactement `http://127.0.0.1:43819/callback` comme adresse de retour. Après l’autorisation, colle l’adresse de retour complète dans la télécommande. Cette étape fonctionne même si l’onglet de retour ne se charge pas. Sur ordinateur, `python3 tools/spotify_remote.py` peut transmettre le retour à l’onglet d’origine. [Tableau de bord Spotify](https://developer.spotify.com/dashboard)

### Envoyer et recevoir du courrier

1. Sur le Wi-Fi de la boîte, ouvre **⚙ Réglages → Appareils associés → Associer cet appareil** depuis le téléphone ou l’ordinateur à associer. Garde le même onglet, compare le repère avec celui de la matrice et saisis le code à six chiffres.
2. Ouvre ensuite la page Acacias dans ce même navigateur, même en 4G ou sur un autre Wi-Fi. Envoie un **sujet**, un texte facultatif et une durée de 5 à 60 minutes. L’association persiste après redémarrage. La boîte accepte jusqu’à quatre appareils. [Page Acacias](https://ouaguenouni.com/Firmware_ESPMat/)
3. Le sujet apparaît sur la matrice. Le destinataire ouvre **Courrier** sur la télécommande locale pour lire le texte, le marquer comme lu ou répondre. Le téléphone suit la réception, la lecture et la réponse. À l’échéance, il indique **Non reçu** ou **Expiré sans lecture** selon le dernier accusé. Les notifications de réponse s’activent dans Acacias sur Android.

Le terminal dispose aussi d’un client pour les messages courts. Avec Node.js 20 ou plus récent, lance `node tools/matrice.mjs associer http://ADRESSE-DE-LA-BOITE` sur le Wi-Fi de la boîte, puis par exemple `node tools/matrice.mjs --duree 30 "À table !"` pour afficher le message pendant 30 secondes. Les réglages locaux permettent de retirer les appareils associés. [Télécharger le client seul](https://github.com/ouaguenouni/Firmware_ESPMat/releases/latest/download/matrice.mjs)

### Installer une version publiée

1. Ouvre **⚙ Réglages → Firmware → Mise à jour par Wi-Fi**, ou directement `/firmware`. Touche **Rechercher une version sur GitHub**.
2. Choisis **Afficher le code sur la matrice**, saisis les six chiffres sur la page, puis touche **Installer**.
3. Laisse la boîte alimentée jusqu’au redémarrage. La mire indique la progression. Vérifie ensuite **Version installée** sur la même page. La maintenance v1.5.3 peut reprendre un transfert Wi-Fi interrompu à partir des octets déjà reçus. Après une coupure de courant, elle recommence le transfert.

Pour migrer une ancienne boîte ESPMat à une seule partition applicative, télécharge et décompresse `installation-usb.zip`. Dans ce dossier, installe `esptool==4.9.0` dans un environnement Python, repère le port avec `python -m serial.tools.list_ports` et lance `python installer_usb.py --port PORT`. L’outil sauvegarde les 4 Mio et vérifie la table avant l’écriture. La sauvegarde contient les réglages et les clés de la boîte et se conserve en privé. L’option `--radio-par-usb` installe aussi la radio pendant cette première migration. [Dernière version stable](https://github.com/ouaguenouni/Firmware_ESPMat/releases/latest)

## Compiler et tester depuis un clone

La CI utilise Python 3.11, PlatformIO Core 6.1.19 et Node.js 22 sous Ubuntu 24.04. En local, les tests demandent Node.js 20 ou plus récent avec npm, un compilateur C++11 et Mbed TLS 2.28 avec ses en-têtes et sa bibliothèque `mbedcrypto`. Sur Ubuntu 24.04, les paquets natifs sont `build-essential` et `libmbedtls-dev`. Les bibliothèques ESP32 et les ressources graphiques sont référencées dans le dépôt. [Configuration PlatformIO](platformio.ini)

```sh
git clone https://github.com/ouaguenouni/Firmware_ESPMat.git
cd Firmware_ESPMat
python3 -m venv .venv
. .venv/bin/activate
python -m pip install platformio==6.1.19
pio run -e esp32dev -e updater
python tools/package_release.py
npm test
```

La première compilation télécharge la chaîne ESP32. Le script de distribution place les deux images, le manifeste et le paquet USB dans `dist/`. Les tests s’exécutent sur ordinateur, sans matrice branchée. Pour une installation de Mbed TLS dans un répertoire personnel, passe `MBEDTLS_PREFIX=/chemin/vers/installation npm test` avec les sous-dossiers `include/` et `lib/`.

Les points d’entrée pour dessiner un cadran, modifier la télécommande et publier une nouvelle version sont dans le guide du dépôt. L’ancien Matrix Studio et ses prototypes se consultent au tag précédant le nettoyage. [AGENTS.md](AGENTS.md) · [Sources historiques de Matrix Studio](https://github.com/ouaguenouni/Firmware_ESPMat/tree/v1.5.3)
