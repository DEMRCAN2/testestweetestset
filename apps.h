#ifndef APPS_H
#define APPS_H

// Page-2 features: Attacks (WPS PIN), Apps (games), AI (offline helper).
// Each runs its own blocking loop on the TFT and returns to the main menu.
namespace Apps {
  void runAttacks();    // WPS PIN attack screen
  void runGamesMenu();  // list of 5 games
  void runAi();         // simple offline question/answer
}

#endif  // APPS_H
