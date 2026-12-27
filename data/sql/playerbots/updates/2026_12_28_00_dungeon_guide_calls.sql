DELETE FROM `ai_playerbot_texts` WHERE `name` IN ('dungeon_guide_start','dungeon_guide_patrol');
INSERT INTO `ai_playerbot_texts` (`name`,`text`,`say_type`,`reply_type`) VALUES
('dungeon_guide_start','I will pull when everyone is ready. Use guide pause to stop or guide follow to lead.',0,0),
('dungeon_guide_patrol','I will intercept the patrol on this bridge. Use guide pause to wait.',0,0);
