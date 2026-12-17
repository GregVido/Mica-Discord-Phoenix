#include "Localization.h"

#include <windows.h>
#include <winrt/base.h>

#include <algorithm>

namespace mica::locale {
namespace {

constexpr auto SettingsKey = L"Software\\Mica Discord Phoenix";
constexpr auto LanguageValue = L"Language";
bool french{};

struct Translation {
    std::wstring_view source;
    wchar_t const* french;
};

constexpr Translation translations[]{
    {L"Acrylic", L"Acrylique"},
    {L"Solid", L"Uni"},
    {L"Colors", L"Couleurs"},
    {L"Window & icon", L"Fenêtre et icône"},
    {L"Surface", L"Zone"},
    {L"Reset this surface", L"Réinitialiser cette zone"},
    {L"Linear", L"Linéaire"},
    {L"Radial", L"Radial"},
    {L"Color", L"Couleur"},
    {L"Color A", L"Couleur A"},
    {L"Color B", L"Couleur B"},
    {L"Swap colors", L"Inverser les couleurs"},
    {L"Gradient angle", L"Angle du dégradé"},
    {L"Angle (°)", L"Angle (°)"},
    {L"Gradient angle in degrees", L"Angle du dégradé en degrés"},
    {L"Full color", L"Couleurs à pleine opacité"},
    {L"With surface opacity", L"Avec l’opacité de la zone"},
    {L"Preview edits live. Apply to keep them at startup.", L"Aperçu en direct dans Discord. Applique tes réglages pour les garder au démarrage."},
    {L"Save changes to update your selected theme.", L"Enregistre tes modifications pour mettre à jour le thème sélectionné."},
    {L"Window base", L"Fond de la fenêtre"},
    {L"Title bar and header", L"Barre de titre et en-tête"},
    {L"Server rail", L"Liste des serveurs"},
    {L"Channels and DMs", L"Salons et messages privés"},
    {L"Main content", L"Contenu principal"},
    {L"Members list", L"Liste des membres"},
    {L"Message composer", L"Zone de rédaction"},
    {L"Account and voice controls", L"Compte et commandes vocales"},
    {L"Cards and controls", L"Cartes et commandes"},
    {L"Profile card background", L"Fond des cartes de profil"},
    {L"Discord accent", L"Couleur d’accent de Discord"},
    {L"Shadows", L"Ombres"},
    {L"Mica theme (*.json)", L"Thème Mica (*.json)"},
    {L"Background images (*.jpg, *.png, *.gif, *.bmp)", L"Images de fond (*.jpg, *.png, *.gif, *.bmp)"},
    {L"Choose a Discord background", L"Choisir un fond pour Discord"},
    {L"Choose a Discord Home icon", L"Choisir une icône d’accueil pour Discord"},
    {L"Themes", L"Thèmes"},
    {L"Settings", L"Paramètres"},
    {L"Discord installations", L"Installations de Discord"},
    {L"Choose a detected client to install, restart or remove the effects.", L"Choisis un client détecté pour installer ou retirer les effets, ou pour redémarrer Discord."},
    {L"Scan again", L"Relancer la détection"},
    {L"Done", L"Terminé"},
    {L"Preview your changes in Discord and save the look you want to keep.", L"Prévisualise les changements dans Discord et enregistre le rendu qui te plaît."},
    {L"Apply to Discord", L"Appliquer à Discord"},
    {L"Theme applied to Discord.", L"Thème appliqué à Discord."},
    {L"Theme library", L"Bibliothèque de thèmes"},
    {L"New theme", L"Nouveau thème"},
    {L"Import theme", L"Importer un thème"},
    {L"Save theme changes", L"Enregistrer les modifications du thème"},
    {L"Rename theme", L"Renommer le thème"},
    {L"Export theme", L"Exporter le thème"},
    {L"Delete theme", L"Supprimer le thème"},
    {L"Backdrop and palette", L"Arrière-plan et palette"},
    {L"Backdrop", L"Arrière-plan"},
    {L"Keep backdrop visible in the background", L"Garder l’arrière-plan visible sans le focus"},
    {L"HDR text protection", L"Lisibilité du texte en HDR"},
    {L"Automatic · Solid on HDR", L"Automatique · Fond uni en HDR"},
    {L"Always solid", L"Toujours en fond uni"},
    {L"Allow transparency on HDR", L"Autoriser la transparence en HDR"},
    {L"Transparency on HDR is experimental.", L"La transparence en HDR est expérimentale."},
    {L"Palette preset", L"Palette prédéfinie"},
    {L"Custom", L"Personnalisé"},
    {L"Keep chat text readable", L"Améliorer la lisibilité des messages"},
    {L"Adds a dark layer behind messages and usernames when the main content is translucent.", L"Ajoute un fond sombre derrière les messages et les pseudos lorsque le contenu principal est translucide."},
    {L"Blur softens the background behind each surface. Lower the surface opacity to reveal more detail.", L"Le flou adoucit l’arrière-plan de chaque zone. Réduis l’opacité pour mieux voir l’effet."},
    {L"Reset palette", L"Réinitialiser la palette"},
    {L"Surface colors, opacity and blur", L"Couleur, opacité et flou par zone"},
    {L"Blur Discord content behind profiles", L"Flouter Discord derrière les profils"},
    {L"Samples the active Discord window locally before you open a profile. Windows may show a capture border. Nothing is recorded or sent.", L"Utilise la fenêtre active de Discord en mémoire avant l’ouverture d’un profil. Windows peut afficher un cadre de capture. Aucun enregistrement ni envoi."},
    {L"Reopen the profile to see the effect. Stops when you close Mica.", L"Rouvre le profil pour voir l’effet. La capture s’arrête à la fermeture de Mica."},
    {L"Optional. Applies only until you close Mica.", L"Facultatif. Actif uniquement jusqu’à la fermeture de Mica."},
    {L"Paused at 0 px. Increase profile blur to resume this session.", L"En pause à 0 px. Augmente le flou du profil pour reprendre."},
    {L"Set profile blur above 0 px to enable this session-only option.", L"Règle le flou du profil au-dessus de 0 px pour activer cette option pour la session."},
    {L"Background image", L"Image de fond"},
    {L"Choose image", L"Choisir une image"},
    {L"Choose background image", L"Choisir une image de fond"},
    {L"Reset blur, zoom and position", L"Réinitialiser le flou, le zoom et la position"},
    {L"Remove background image", L"Retirer l’image de fond"},
    {L"Opacity", L"Opacité"},
    {L"Background image opacity", L"Opacité de l’image de fond"},
    {L"Blur", L"Flou"},
    {L"Background image blur in pixels", L"Flou de l’image de fond en pixels"},
    {L"Background image zoom", L"Zoom de l’image de fond"},
    {L"Background image horizontal position", L"Position horizontale de l’image de fond"},
    {L"Background image vertical position", L"Position verticale de l’image de fond"},
    {L"Window frame", L"Cadre de la fenêtre"},
    {L"Border", L"Bordure"},
    {L"Default", L"Par défaut"},
    {L"Custom color", L"Couleur personnalisée"},
    {L"Hidden", L"Masquée"},
    {L"Window border color", L"Couleur de la bordure de la fenêtre"},
    {L"Corners", L"Coins"},
    {L"Window border", L"Bordure de la fenêtre"},
    {L"Window corners", L"Coins de la fenêtre"},
    {L"Square", L"Carrés"},
    {L"Small radius", L"Légèrement arrondis"},
    {L"Rounded", L"Arrondis"},
    {L"Discord Home icon", L"Icône d’accueil de Discord"},
    {L"Discord logo", L"Logo Discord"},
    {L"Animated flame", L"Flamme animée"},
    {L"Custom image", L"Image personnalisée"},
    {L"Manage Windows shortcuts, diagnostics and app updates.", L"Gère les raccourcis Windows, les diagnostics et les mises à jour de Mica."},
    {L"App updates", L"Mises à jour de Mica"},
    {L"Checking for updates…", L"Recherche de mises à jour…"},
    {L"Check for updates", L"Rechercher des mises à jour"},
    {L"Download and install", L"Télécharger et installer"},
    {L"Windows launch options", L"Options de démarrage Windows"},
    {L"Create desktop and Start menu shortcuts", L"Créer les raccourcis sur le Bureau et dans le menu Démarrer"},
    {L"Mica shortcuts created.", L"Raccourcis de Mica créés."},
    {L"Open themed Discord when signing in", L"Ouvrir Discord avec le thème à l’ouverture de session"},
    {L"Use the Discord shortcut in my Start menu", L"Utiliser le raccourci Discord du menu Démarrer"},
    {L"Windows sign-in setting updated.", L"Option d’ouverture de session mise à jour."},
    {L"Discord Start menu shortcut updated.", L"Raccourci Discord du menu Démarrer mis à jour."},
    {L"Open theme files and launch logs", L"Ouvrir les fichiers de thèmes et les journaux"},
    {L"No Discord installations found", L"Aucune installation de Discord détectée"},
    {L"{} Discord client found", L"{} client Discord détecté"},
    {L"{} Discord clients found", L"{} clients Discord détectés"},
    {L"Install Discord, then scan again.", L"Installe Discord, puis relance la détection."},
    {L"Effects are applied when the selected client opens through its official launcher.", L"Les effets s’appliquent quand tu ouvres le client via son lanceur officiel."},
    {L"Not installed · {}", L"Non installés · {}"},
    {L" · No effects", L" · Sans effets"},
    {L" · Applying effects", L" · Application des effets"},
    {L" · Mica active", L" · Mica actif"},
    {L" · Window effects only", L" · Effets de fenêtre uniquement"},
    {L"Closed", L"Fermé"},
    {L"Open", L"Ouvert"},
    {L"Running in background", L"Actif en arrière-plan"},
    {L"Open Discord", L"Ouvrir Discord"},
    {L"Restart with effects", L"Redémarrer avec les effets"},
    {L"Install effects", L"Installer les effets"},
    {L"Remove effects", L"Retirer les effets"},
    {L"Applies when Phoenix opens", L"S’applique au lancement de Phoenix"},
    {L"Effects installed", L"Effets installés"},
    {L"Waiting for Discord to finish starting, then restarting with your theme…", L"En attente du démarrage de Discord, puis redémarrage avec ton thème…"},
    {L"Waiting for Discord to finish starting, then removing the effects…", L"En attente du démarrage de Discord, puis retrait des effets…"},
    {L"Windows effects installed", L"Effets Windows installés"},
    {L"Mica is live", L"Mica est actif"},
    {L"{} restarted with Windows effects. This renderer does not support native surfaces.", L"{} a redémarré avec les effets Windows. Ce moteur de rendu ne prend pas en charge les surfaces natives."},
    {L"{} restarted through its official launcher.", L"{} a redémarré via son lanceur officiel."},
    {L"Effects removed from {}.", L"Effets retirés de {}."},
    {L"Current editor", L"Réglages actuels"},
    {L"Select a theme to use it at startup, or apply your own settings.", L"Sélectionne un thème à utiliser au démarrage ou applique tes propres réglages."},
    {L"Selected themes load when Discord starts. Save changes to keep your edits.", L"Le thème sélectionné se charge au démarrage de Discord. Enregistre-le pour conserver tes modifications."},
    {L"Cancel", L"Annuler"},
    {L"Switch themes?", L"Changer de thème ?"},
    {L"Discard edits", L"Ignorer les modifications"},
    {L"The current theme has unsaved edits.", L"Le thème actuel contient des modifications non enregistrées."},
    {L"Create a theme", L"Créer un thème"},
    {L"Rename", L"Renommer"},
    {L"Create", L"Créer"},
    {L"Theme name", L"Nom du thème"},
    {L"e.g. Amber Night", L"p. ex. Nuit ambrée"},
    {L"A theme already uses that name.", L"Ce nom est déjà utilisé par un thème."},
    {L"Theme renamed.", L"Thème renommé."},
    {L"Theme created.", L"Thème créé."},
    {L"Changes saved to your theme library.", L"Modifications enregistrées dans la bibliothèque de thèmes."},
    {L"Delete theme?", L"Supprimer le thème ?"},
    {L"Delete", L"Supprimer"},
    {L"Remove “{}” and return to your last custom settings?", L"Supprimer « {} » et rétablir tes derniers réglages personnalisés ?"},
    {L"Theme deleted.", L"Thème supprimé."},
    {L"Theme imported into your library.", L"Thème importé dans la bibliothèque."},
    {L"Theme exported.", L"Thème exporté."},
    {L"{} color", L"Couleur — {}"},
    {L"{} opacity", L"Opacité — {}"},
    {L"{} blur", L"Flou — {}"},
    {L"Buttons, banners and highlights", L"Boutons, bannières et éléments mis en évidence"},
    {L"0% hides shadows", L"0 % masque les ombres"},
    {L"Restore Discord blue and original opacity", L"Rétablir le bleu de Discord et l’opacité d’origine"},
    {L"Background blur in pixels. Set to zero to turn it off for this surface.", L"Intensité du flou en pixels. À 0, le flou est désactivé sur cette zone."},
    {L"Loading background…", L"Chargement de l’image de fond…"},
    {L"Choose a JPG, PNG, GIF or BMP up to 16 MB. The image fills the Discord window.", L"Choisis un fichier JPG, PNG, GIF ou BMP de 16 Mo maximum. L’image remplit la fenêtre Discord."},
    {L"Solid mode hides the background. Choose a translucent backdrop and HDR setting. Theme exports include the image.", L"Le mode uni masque l’image. Choisis un arrière-plan translucide et un réglage HDR compatible. L’image est incluse à l’exportation du thème."},
    {L"Zoom in to adjust the crop. Blur is shown live in Discord. Theme exports include the original file.", L"Zoome pour ajuster le cadrage. Le flou se met à jour dans Discord. Le fichier d’origine est inclus à l’exportation du thème."},
    {L"Preview unavailable", L"Aperçu indisponible"},
    {L"No background image", L"Aucune image de fond"},
    {L"Flame color  {}", L"Couleur de la flamme  {}"},
    {L"This image is included when you export the theme.", L"Cette image est incluse à l’exportation du thème."},
    {L"Customize the Home button at the top of the server list. Supports JPG, PNG, GIF and BMP.", L"Personnalise le bouton d’accueil en haut de la liste des serveurs. Formats JPG, PNG, GIF et BMP."},
    {L"Checking GitHub Releases…", L"Recherche de versions sur GitHub…"},
    {L"Version {} is available.", L"La version {} est disponible."},
    {L"An update is available in Settings.", L"Une mise à jour est disponible dans les paramètres."},
    {L"Update check failed. {}", L"La recherche de mises à jour a échoué. {}"},
    {L"You’re up to date.", L"Mica est à jour."},
    {L"Quit the Mica-managed Discord session before installing an update.", L"Ferme la session Discord gérée par Mica avant d’installer la mise à jour."},
    {L"Downloading and verifying the installer…", L"Téléchargement et vérification de l’installeur…"},
    {L"Quit Discord before running the verified installer.", L"Ferme Discord avant de lancer l’installeur vérifié."},
    {L"Language", L"Langue"},
    {L"System default", L"Langue de Windows"},
    {L"On", L"Activé"},
    {L"Off", L"Désactivé"},
    {L"The language could not be saved.", L"Impossible d’enregistrer la langue."},
    {L"%", L" %"},
    {L"Windows could not start the image decoder.", L"Windows n’a pas pu démarrer le décodeur d’images."},
    {L"Choose a JPG, PNG, GIF or BMP image.", L"Choisis une image JPG, PNG, GIF ou BMP."},
    {L"The image is too large to use as an icon.", L"L’image est trop grande pour servir d’icône."},
    {L"Choose a shorter or smaller animated GIF.", L"Choisis un GIF animé moins volumineux ou plus court."},
    {L"Choose an image file no larger than 2 MB.", L"Choisis une image de 2 Mo maximum."},
    {L"The icon file could not be read.", L"Impossible de lire le fichier de l’icône."},
    {L"The icon attachment is missing.", L"Le fichier joint de l’icône est manquant."},
    {L"The icon could not be saved in the theme library.", L"Impossible d’enregistrer l’icône dans la bibliothèque de thèmes."},
    {L"Discord Phoenix has not finished starting. Wait for its window to finish loading and try again.", L"Discord Phoenix n’a pas fini de démarrer. Attends que sa fenêtre soit chargée, puis réessaie."},
    {L"Discord could not be fully closed. Quit it from the notification area and try again.", L"Impossible de fermer complètement Discord. Quitte-le depuis la zone de notification, puis réessaie."},
    {L"Discord is still closing. Try again in a moment.", L"Discord est encore en train de se fermer. Réessaie dans un instant."},
    {L"The renderer log could not be opened.", L"Impossible d’ouvrir le journal de rendu."},
    {L"The installed channels could not be read.", L"Impossible de lire la liste des clients installés."},
    {L"The installed channels could not be saved.", L"Impossible d’enregistrer la liste des clients installés."},
    {L"The Discord channel could not be saved.", L"Impossible d’enregistrer le client Discord sélectionné."},
    {L"This Discord installation is no longer available.", L"Cette installation de Discord n’est plus disponible."},
    {L"Install this Discord channel before configuring Mica.", L"Installe ce client Discord avant de configurer Mica."},
    {L"Another Discord setup operation is in progress.", L"Une autre opération de configuration est en cours."},
    {L"The Discord monitor did not become ready. Try installing the effects again.", L"La surveillance de Discord n’a pas démarré. Essaie de réinstaller les effets."},
    {L"Discord fell back to Electron. Use Discord Settings → Phoenix to switch back after Phoenix can finish starting.", L"Discord est revenu à Electron. Dans les paramètres de Discord, sélectionne Phoenix une fois que ce client peut démarrer correctement."},
    {L"Mica was registered, but Discord has not confirmed the effects. ", L"Mica est configuré, mais Discord n’a pas confirmé l’application des effets. "},
    {L"Check the launch log in Settings.", L"Consulte le journal de démarrage dans les paramètres."},
    {L" was not found. Install it or select another channel.", L" est introuvable. Installe ce client ou sélectionnes-en un autre."},
    {L"The Discord shortcut was not found in your Start menu. Create the Mica shortcuts instead.", L"Le raccourci Discord est introuvable dans le menu Démarrer. Crée les raccourcis de Mica."},
    {L"The existing shortcut has a custom target. Create the Mica shortcuts instead.", L"Le raccourci existant utilise une cible personnalisée. Crée les raccourcis de Mica."},
    {L"The original Discord shortcut backup is missing.", L"La sauvegarde du raccourci Discord d’origine est manquante."},
    {L"Invalid RGB color.", L"Couleur RVB non valide."},
    {L"This theme or profile file is too large.", L"Ce fichier de thème ou de profil est trop volumineux."},
    {L"The profile file could not be opened.", L"Impossible d’ouvrir le fichier de profil."},
    {L"The profile file could not be read.", L"Impossible de lire le fichier de profil."},
    {L"This file does not contain a valid JSON profile.", L"Ce fichier ne contient pas de profil JSON valide."},
    {L"The profile could not be saved.", L"Impossible d’enregistrer le profil."},
    {L"This theme is missing its palette or backdrop.", L"Il manque la palette ou l’arrière-plan de ce thème."},
    {L"Enter a theme name with 1 to 64 characters.", L"Saisis un nom de thème de 1 à 64 caractères."},
    {L"This theme library version is unsupported.", L"Cette version de la bibliothèque de thèmes n’est pas prise en charge."},
    {L"The library supports up to 128 themes.", L"La bibliothèque peut contenir jusqu’à 128 thèmes."},
    {L"The theme library is busy. Try again.", L"La bibliothèque de thèmes est occupée. Réessaie."},
    {L"The theme library changed in another window. Reopen Mica before saving again.", L"La bibliothèque de thèmes a été modifiée dans une autre fenêtre. Rouvre Mica avant d’enregistrer."},
    {L"Choose a location for the theme's images.", L"Choisis un emplacement pour les images du thème."},
    {L"A theme image is missing, invalid or too large.", L"Une image du thème est manquante, non valide ou trop grande."},
    {L"Choose an exported Mica Discord Phoenix theme or a saved profile.", L"Choisis un thème exporté depuis Mica Discord Phoenix ou un profil enregistré."},
    {L"The live profile is busy.", L"L’aperçu du profil est occupé."},
    {L"Windows could not open this background image.", L"Windows n’a pas pu ouvrir cette image de fond."},
    {L"The background image is damaged or incomplete.", L"L’image de fond est endommagée ou incomplète."},
    {L"The GIF background is damaged or incomplete.", L"Le GIF de fond est endommagé ou incomplet."},
    {L"Choose a GIF up to 9 megapixels and 8,192 pixels per side.", L"Choisis un GIF de 9 mégapixels maximum, sans dépasser 8 192 pixels par côté."},
    {L"Choose a shorter or smaller animated GIF background.", L"Choisis un GIF de fond moins volumineux ou plus court."},
    {L"The BMP file is incomplete.", L"Le fichier BMP est incomplet."},
    {L"Choose a JPG, PNG, GIF or BMP background.", L"Choisis un fond JPG, PNG, GIF ou BMP."},
    {L"Choose a background up to 40 megapixels and 16,384 pixels per side.", L"Choisis un fond de 40 mégapixels maximum, sans dépasser 16 384 pixels par côté."},
    {L"Choose an available background image no larger than 16 MB.", L"Choisis une image de fond accessible de 16 Mo maximum."},
    {L"The background image could not be read.", L"Impossible de lire l’image de fond."},
    {L"The background image is missing.", L"L’image de fond est manquante."},
    {L"Choose a background image no larger than 16 MB.", L"Choisis une image de fond de 16 Mo maximum."},
    {L"The background image could not be saved in the theme library.", L"Impossible d’enregistrer l’image de fond dans la bibliothèque de thèmes."},
    {L"This release has no verified Windows x64 installer.", L"Cette version ne propose aucun installeur Windows x64 vérifié."},
    {L"The installer size does not match the published release.", L"La taille de l’installeur diffère de celle publiée."},
    {L"The installer SHA-256 does not match the published release.", L"L’empreinte SHA-256 de l’installeur diffère de celle publiée."},
    {L"The verified installer could not be saved.", L"Impossible d’enregistrer l’installeur vérifié."},
};

wchar_t const* Find(std::wstring_view text) noexcept
{
    auto const entry = std::ranges::find(translations, text, &Translation::source);
    return entry == std::end(translations) ? nullptr : entry->french;
}

}

Preference Load() noexcept
{
    wchar_t value[8]{};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, SettingsKey, LanguageValue, RRF_RT_REG_SZ,
                     nullptr, value, &size) == ERROR_SUCCESS) {
        std::wstring_view const language(value);
        if (language == L"fr") return Preference::French;
        if (language == L"en") return Preference::English;
    }
    return Preference::System;
}

void Save(Preference preference)
{
    std::wstring_view value = L"system";
    if (preference == Preference::French) value = L"fr";
    if (preference == Preference::English) value = L"en";
    if (RegSetKeyValueW(HKEY_CURRENT_USER, SettingsKey, LanguageValue, REG_SZ, value.data(),
                        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) != ERROR_SUCCESS) {
        throw winrt::hresult_error(E_FAIL, Tr(L"The language could not be saved."));
    }
}

bool IsFrench(Preference preference) noexcept
{
    if (preference == Preference::System) return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_FRENCH;
    return preference == Preference::French;
}

void Use(Preference preference) noexcept { french = IsFrench(preference); }
bool French() noexcept { return french; }

wchar_t const* Tr(wchar_t const* text) noexcept
{
    if (french) {
        if (auto const translation = Find(text)) return translation;
    }
    return text;
}

std::wstring Message(std::wstring_view text)
{
    if (french) {
        if (auto const translation = Find(text)) return translation;

        constexpr std::wstring_view prefix = L"Mica was registered, but Discord has not confirmed the effects. ";
        constexpr std::wstring_view suffix = L" was not found. Install it or select another channel.";
        if (text.starts_with(prefix)) return Find(prefix) + Message(text.substr(prefix.size()));
        if (text.ends_with(suffix)) return std::wstring(text.substr(0, text.size() - suffix.size())) + Find(suffix);
    }
    return std::wstring(text);
}

}
