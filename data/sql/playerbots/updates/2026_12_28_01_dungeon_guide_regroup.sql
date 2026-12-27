DELETE FROM `ai_playerbot_texts` WHERE `name` = 'dungeon_guide_regroup';
INSERT INTO `ai_playerbot_texts` (`name`,`text`,`say_type`,`reply_type`) VALUES
('dungeon_guide_regroup','A party member cannot reach me. Use guide follow to regroup or guide resume to retry.',0,0);
