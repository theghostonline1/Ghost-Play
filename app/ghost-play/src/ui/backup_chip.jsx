// While a disc backs up (screens/drive.jsx), the top bar shows how far it is, on every screen.
import {memo} from 'react';
import {View, Text} from '@ps5-react/core';
import {COLOR, Icon} from './kit.jsx';
import {percent, useBackup} from '../data/discs.js';

export const BackupChip = memo(function BackupChip() {
  const backup = useBackup();
  if (backup.state !== 'running') return null;
  return (
    <View className="flex-row items-center h-10 px-[14px] gap-[8px] rounded-full bg-panel/75 border-2 border-line">
      <Icon name="download" size={18} color={COLOR.accent} />
      <Text className="font-semi text-[14px] text-snow">{`Backing up ${percent(backup)}%`}</Text>
    </View>
  );
});
