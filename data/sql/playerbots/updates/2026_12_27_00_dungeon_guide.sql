DELETE FROM `ai_playerbot_texts` WHERE `name` IN ('dungeon_guide_offer','dungeon_guide_boss','dungeon_guide_blocked');
INSERT INTO `ai_playerbot_texts` (`name`,`text`,`say_type`,`reply_type`) VALUES
('dungeon_guide_offer','I can lead this dungeon. Use guide lead to start or guide follow to take over.',0,0),
('dungeon_guide_boss','Ready for the boss? Use guide ready or guide pause.',0,0),
('dungeon_guide_blocked','I cannot reach the next objective. Use guide follow or guide resume.',0,0);
