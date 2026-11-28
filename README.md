# Firmware ESPMat

Firmware de la radio à matrice HUB75 de 64 × 32 pixels, avec un ESP32 classique de 4 Mio. Les mises à jour passent par le Wi-Fi de la maison et les [versions stables de ce dépôt](https://github.com/ouaguenouni/Firmware_ESPMat/releases).

## Mettre la télécommande sur l’écran d’accueil de l’iPhone

Sur le Wi-Fi de la boîte, ouvre sa télécommande dans Safari. Touche **Partager → Sur l’écran d’accueil**. Si Safari propose **Ouvrir comme app web**, active-le, puis touche **Ajouter**. L’icône **Radio Acacias** ouvre les cadrans.

À partir de la v1.5.2, **⚙ Réglages → Télécommande sur iPhone → Télécharger l’icône de cette boîte** fournit aussi un fichier `.mobileconfig`. Ouvre-le depuis Safari, autorise le téléchargement et touche **Réglages → Profil téléchargé → Installer** sur l’iPhone. Ce profil contient un seul raccourci supprimable vers le nom local de la boîte, qui reste valable quand son adresse IP change. [Guide Apple pour l’écran d’accueil](https://support.apple.com/fr-fr/guide/iphone/iphea86e5236/ios) · [Installer un profil sur l’iPhone](https://support.apple.com/fr-fr/102400)

## Mettre la radio à jour

1. Sur ton téléphone ou ton ordinateur connecté au même Wi-Fi, ouvre le panneau habituel de la matrice.
2. Ouvre **⚙ Réglages → Mise à jour par Wi-Fi**, puis **Rechercher une version sur GitHub**. La page affiche la version installée et la version disponible.
3. Si une nouvelle version est proposée, choisis **Afficher le code sur la matrice**. Recopie les six chiffres de l’écran et appuie sur **Installer**.
4. Laisse la radio alimentée. La mire **PLEASE STAND BY** affiche le pourcentage du téléchargement, puis **VERIF** pendant le contrôle du fichier. La page indique la version installée après le redémarrage.

Tu peux aussi ajouter `/firmware` à l’adresse de la matrice. Les réglages Wi-Fi, les préférences et la rotation de l’écran sont conservés.

![Mire de mise à jour de la matrice, avec ses quatre cadrans et son bandeau PLEASE STAND BY](media/standby.png)

**Premier passage depuis une v1.3.x**. L’ancienne maintenance garde l’écran éteint pendant le téléchargement de la nouvelle radio. Au redémarrage, la v1.4.0 affiche la mire et installe à son tour la maintenance par Wi-Fi. Laisse-la terminer ce second téléchargement. Les mises à jour suivantes affichent la mire dès la connexion. Le bouton **Voir la mire sur la matrice · 5 s** permet ensuite de l’essayer et de retrouver automatiquement son cadran.

## Cadrans rétro et lecture Spotify

Sur le même Wi-Fi, ouvre la page d’accueil de la boîte. Choisis **Motel Azur**, **Orbite 61**, **Col des neiges** ou **Abribus d’Acacias** pour afficher l’heure de Paris et les décomptes de la C1 à Glaïeuls et du 11 à Acacias. Deux tirets de chaque côté du séparateur indiquent une attente inconnue.

Dans **⚙ Réglages → Microsillon · Spotify**, saisis le **Client ID public** de ton application Spotify. Le même navigateur peut reprendre celui du contrôleur Musique si tu utilises la même adresse pour la matrice. Dans les réglages de l’application Spotify, active **Web API** et autorise exactement le retour `http://127.0.0.1:43819/callback`. Le compte propriétaire d’une application en mode développement doit être Premium. [Réglages Spotify](https://developer.spotify.com/dashboard) · [Mode développement](https://developer.spotify.com/documentation/web-api/concepts/quota-modes)

Choisis **Associer mon compte Spotify**, accepte la lecture du morceau en cours chez Spotify, puis colle l’adresse de retour complète dans le panneau. Si tu fais l’association depuis un ordinateur, le petit serveur local `python3 tools/spotify_remote.py` peut transmettre ce retour automatiquement. L’étape manuelle fonctionne aussi depuis le téléphone, même si l’onglet de retour affiche une erreur de connexion.

Une fois associé, l’ESP32 consulte Spotify lui-même, environ toutes les huit secondes lorsque le Wi-Fi est disponible. Pendant un morceau de ton compte, **Microsillon** affiche le titre, l’artiste et la progression. La pause ou l’arrêt ramène le cadran précédent. Le son continue sur le lecteur Spotify choisi. Une panne du service fait revenir les bus après au plus trente secondes de données périmées. **Dissocier mon compte** efface l’autorisation mémorisée sur cette radio. [Lecture en cours](https://developer.spotify.com/documentation/web-api/reference/get-the-users-currently-playing-track)

## Envoyer un message depuis Internet

La version **v1.3.0** retire toutes les associations de messages des versions précédentes au premier démarrage. Dans **⚙ Réglages → Appareils associés** (`/radio#messages`), le compteur doit alors indiquer **Aucun appareil associé**. Le passage à la v1.5.1 conserve les associations créées depuis la v1.3.0. L’ESP32 accepte jusqu’à quatre appareils, chacun avec sa propre clé. Les nouvelles associations survivent aux redémarrages.

### Associer un téléphone ou un navigateur d’ordinateur

1. Connecte **l’appareil à associer** au Wi-Fi de la matrice. Dans son navigateur habituel, en mode normal, ouvre la page locale **⚙ Réglages → Appareils associés**.
2. Touche **Associer cet appareil**, puis **Continuer**. Garde le même onglet pendant les allers-retours entre le cadran et la page Acacias. L’invitation dure trois minutes.
3. Compare le **repère de six caractères** du navigateur avec celui de l’écran physique. S’ils correspondent, saisis dans le navigateur les **six chiffres** affichés en dessous et touche **Valider l’association**. Attends **Appareil associé**.
4. Enregistre la [page Acacias](https://ouaguenouni.com/Firmware_ESPMat/) en favori. Sur Android, tu peux aussi utiliser **Ajouter à l’écran d’accueil** dans Chrome. Sur un autre Wi-Fi ou en 4G/5G, rouvre-la dans ce même navigateur, écris ton texte, choisis la durée et touche **Envoyer**.

La clé privée reste dans le navigateur. Effacer ses données, changer de navigateur ou utiliser un autre profil demande une nouvelle association. Un visiteur ordinaire voit la signature Acacias. Aucun formulaire d’association n’est proposé sur l’accueil public.

### Associer un ordinateur pour utiliser le terminal

1. Utilise Node.js 20 ou plus récent et le fichier `matrice.mjs` de la [dernière version](https://github.com/ouaguenouni/Firmware_ESPMat/releases/latest/download/matrice.mjs). Les exemples ci-dessous utilisent le raccourci `matrice`. Tu peux le remplacer par `node /chemin/vers/matrice.mjs` (ou par `node .\matrice.mjs` dans PowerShell).
2. Connecte l’ordinateur au Wi-Fi de la matrice. Sa page locale **Appareils associés → Utiliser le terminal de l’ordinateur** indique la commande `matrice associer http://ADRESSE-DE-LA-MATRICE`.
3. Compare le repère du terminal avec celui du cadran. S’ils correspondent, saisis dans le terminal les six chiffres de l’écran. Le terminal confirme l’association.
4. Depuis une autre connexion, utilise `matrice "À table !"` pour 20 secondes, ou `matrice --duree 30 "J’arrive"` pour 30 secondes. La clé privée du terminal reste dans `~/.config/espmat/ordinateur.pem`.

### Gérer les accès

Sur le réseau local, **Tout désassocier → Confirmer la désassociation** retire tous les émetteurs après saisie du code affiché sur la matrice. Le compteur revient à zéro. Sur un ancien appareil, **Oublier l’association dans ce navigateur** ou la commande `matrice oublier` efface aussi le lien mémorisé localement.

### Envoyer, lire et répondre

1. Depuis le navigateur associé, écris un **sujet** et éventuellement un **texte long**. Choisis 5, 15, 30 ou 60 minutes. L’heure limite part de l’envoi. Un redémarrage ou un retour du Wi-Fi conserve la même échéance.
2. La boîte affiche le sujet. Sur le Wi-Fi de la boîte, ouvre sa télécommande puis touche le courrier pour lire le texte complet. **Marquer comme lu et retirer** confirme la lecture. Pour répondre, écris une courte phrase puis touche **Répondre et retirer**. Le cadran habituel revient lorsque le dernier message est retiré.
3. Sur le téléphone émetteur, **Reçu par la boîte** confirme l’enregistrement du courrier par la matrice. **Lu** ou **Réponse reçue** suit l’action de la personne. À l’échéance, le sujet et le texte disparaissent de la boîte. Le téléphone affiche **Non reçu** en l’absence de confirmation ou **Expiré sans lecture** si seule la boîte a confirmé. Une confirmation reçue plus tard actualise le suivi.
4. Sur Android, touche **Activer les notifications** dans Acacias et autorise-les. Une réponse peut alors déclencher **On t’a répondu**, même écran verrouillé. Touche l’alerte pour lire la réponse dans Acacias. Les confirmations de réception et de lecture apparaissent dans le suivi.

Le relais transporte le courrier et les confirmations chiffrés. La boîte relève normalement les nouveaux envois à six secondes d’intervalle. Six courriers peuvent attendre simultanément. Pour un téléphone resté hors ligne, la boîte peut renvoyer les seize derniers justificatifs pendant sept jours, avec la réponse éventuelle. Le sujet et le texte d’origine sont effacés à l’échéance ou au retrait. Les commandes courtes du terminal gardent leur durée habituelle.

La page est hébergée sur GitHub Pages. Pour publier une nouvelle version de `docs/` déjà enregistrée dans Git, lance `git subtree push --prefix=docs origin gh-pages`.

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

L’environnement PlatformIO `esp32dev` produit le firmware de la boîte. Les pages Studio, le Bluetooth, les démos et les outils de création restent disponibles dans les sources et se compilent avec `pio run -e studio`.

Le workflow **Publier le firmware** compile la boîte et sa maintenance et lance les tests. Il publie `firmware.bin`, `updater.bin`, leur manifeste, le paquet d’installation USB et la commande `matrice.mjs` dans la même GitHub Release. Le panneau propose ensuite la nouvelle version. Chaque version publiée garde son propre tag et ses fichiers.

Si le programme de maintenance évolue, augmente aussi la révision dans `ESPMAT_RECOVERY_ID`. Au premier démarrage de la nouvelle radio, une matrice équipée de l’ancienne révision téléchargera la nouvelle maintenance depuis la même version GitHub.

Pour vérifier une version en local, utilise la chaîne PlatformIO du projet.

```sh
pio run -e esp32dev -e updater
python3 tools/package_release.py --tag v1.5.1
python3 tools/build_ui.py
sh tools/test_live.sh dist/manifest.json
python3 tests/update_release_test.py
```

Remplace le tag d’exemple par la version en cours. La version boîte embarque ses quatre cadrans et la télécommande locale.

## En cas d’interruption

Si GitHub est inaccessible avant l’écriture de la radio, la maintenance relance la radio existante. Une fois l’écriture commencée, la maintenance reste disponible dans sa propre partition et réessaie après le retour du réseau ou du courant. Consulte `/firmware` pour suivre la reprise. La radio redémarre après vérification du modèle, de la version, de la taille, de l’empreinte SHA-256 et du format ESP32.

À partir de la maintenance v1.5.3, une coupure Wi-Fi pendant un transfert déclenche une demande des octets manquants à GitHub. La page indique où reprend le téléchargement. Si la boîte perd son alimentation, le prochain essai reprend depuis le début.

Quand la radio met à jour la maintenance, elle écrit dans l’autre partition et reste elle-même démarrable. Si le téléchargement de la maintenance échoue, ouvre **Mise à jour → Terminer l’installation de la mire** et valide avec le code de la matrice pour réessayer en Wi-Fi.

La musique de démonstration *Summer Park* de Scribe est sous CC0. Les décors Kenney et le décodeur GIF sont accompagnés de leurs notices. [Summer Park](https://opengameart.org/content/summer-park-8bit-tune-loop) · [Décors](media/kenney-streets/PROVENANCE.md) · [Décodeur GIF](web/vendor/README.md)
