# SPDX-License-Identifier: GPL-3.0-only
param([Parameter(Mandatory=$true)][string]$AppDirectory,[ValidateSet('en-US','zh-CN')][string]$Language='en-US',[switch]$RequireMixedDpi,[ValidateSet('All','Archive','Remote')]$Suite='All')
$ErrorActionPreference='Stop'
Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
. (Join-Path $PSScriptRoot '../../../tests/screenshots.ps1')
$script:ScreenshotPrefix="native-$Language-"
$AppDirectory=(Resolve-Path $AppDirectory).Path
$root=Join-Path $env:TEMP ('ArchiveFSUI-'+[guid]::NewGuid().ToString('N'))
$settings=Join-Path $env:LOCALAPPDATA 'WinArchiveFSPro\unc.json'
$backup=if(Test-Path $settings){[IO.File]::ReadAllBytes($settings)}else{$null}
$remoteSettings=Join-Path (Split-Path -Parent $settings) 'remote-connections.json'
$remoteBackup=if(Test-Path $remoteSettings){[IO.File]::ReadAllBytes($remoteSettings)}else{$null}
$remoteServer=$null
$s3Server=$null
$cli=Join-Path $AppDirectory 'archivefs.exe'
$gui=Join-Path $AppDirectory 'WinArchiveFSPro.exe'
$alias='ui-'+[guid]::NewGuid().ToString('N').Substring(0,8)
$p=$null
function Find-Id($parent,[string]$id){$condition=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::AutomationIdProperty,$id);$parent.FindFirst([System.Windows.Automation.TreeScope]::Descendants,$condition)}
function Wait-Until([scriptblock]$condition,[string]$description,[int]$seconds=40){
  $until=[DateTime]::UtcNow.AddSeconds($seconds)
  $lastError=$null
  do{
    try{$result=&$condition;if($result){return $result}}
    catch{$lastError=$_.Exception.GetType().Name}
    Start-Sleep -Milliseconds 200
  }while([DateTime]::UtcNow -lt $until)
  if($lastError){throw "Timeout: $description (last exception: $lastError)"}
  throw "Timeout: $description"
}
function Control($window,[string]$id,[bool]$enabled=$true){Wait-Until { $c=Find-Id $window $id; if($c -and (!$enabled -or $c.Current.IsEnabled)){return $c} } "control $id"}
function Window($process,[string]$id){
  $desktop=[System.Windows.Automation.AutomationElement]::RootElement
  $cond=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty,$process.Id)
  try {
    Wait-Until {
      foreach($w in $desktop.FindAll([System.Windows.Automation.TreeScope]::Children,$cond)){
        if(Find-Id $w $id){return $w}
      }
      $process.Refresh()
      if($process.MainWindowHandle -ne [IntPtr]::Zero){
        $w=[System.Windows.Automation.AutomationElement]::FromHandle($process.MainWindowHandle)
        if($w -and (Find-Id $w $id)){return $w}
      }
    } "window $id"
  } catch {
    $process.Refresh()
    if($process.HasExited){throw "Process exited while opening $id (exit $($process.ExitCode))"}
    foreach($w in $desktop.FindAll([System.Windows.Automation.TreeScope]::Children,$cond)){
      $status=Find-Id $w 'StatusText'
      if($status){Write-Host "Window status: $($status.Current.Name)"}
    }
    Save-WindowScreenshot $process "window-timeout-$id"
    throw
  }
}
function Browser-MenuItem($w,[string]$id){
  if(!(Activate-TestWindow $p)){throw 'Cannot activate application for browser context menu'}
  $list=Show-Control $w 'FileList'
  $bounds=$list.Current.BoundingRectangle
  if($bounds.Width -le 2 -or $bounds.Height -le 2){throw 'Browser file list has no clickable area'}
  $x=[int](($bounds.Left+$bounds.Right)/2)
  $y=[int]($bounds.Bottom-16)
  [WindowCapture]::RightClick($x,$y)
  $desktop=[System.Windows.Automation.AutomationElement]::RootElement
  $processCondition=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty,$p.Id)
  return Wait-Until {
    foreach($window in $desktop.FindAll([System.Windows.Automation.TreeScope]::Children,$processCondition)){
      $element=Find-Id $window $id
      if($element -and !$element.Current.IsOffscreen){return $element}
    }
  } "browser context menu item $id" 8
}
function Invoke-BrowserMenu($w,[string]$id){
  $item=Browser-MenuItem $w $id
  $item.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
}
function Assert-BrowserMenuEnabled($w,[string]$id,[bool]$expected){
  $item=Browser-MenuItem $w $id
  if($item.Current.IsEnabled -ne $expected){throw "Browser context menu enabled state mismatch: $id expected=$expected"}
  [System.Windows.Forms.SendKeys]::SendWait('{ESC}')
}
function Assert-LargeDefaultWindow($process,$w){
  $process.Refresh()
  $screen=[System.Windows.Forms.Screen]::FromHandle($process.MainWindowHandle)
  $bounds=$w.Current.BoundingRectangle
  if($screen.WorkingArea.Width -ge 1550 -and $bounds.Width -lt 1450){
    throw "Default window is too narrow for a large desktop: $($bounds.Width) px"
  }
  if($screen.WorkingArea.Height -ge 950 -and $bounds.Height -lt 900){
    throw "Default window is too short for a large desktop: $($bounds.Height) px"
  }
  Write-Host "PASS large default window: $($bounds.Width)x$($bounds.Height)"
}
function Assert-ControlWithinWindow($w,[string]$id,[bool]$visible=$true){
  $element=Control $w $id $false
  $r=$element.Current.BoundingRectangle
  $bounds=$w.Current.BoundingRectangle
  if(($visible -and $element.Current.IsOffscreen) -or $r.Width -le 0 -or $r.Height -le 0 -or $r.Left -lt $bounds.Left-3 -or $r.Right -gt $bounds.Right+3){
    throw "Control is clipped or outside the window: $id ($r)"
  }
  return $r
}
function Assert-TwoColumnLayout($w,[string]$leftId,[string]$rightId,[double]$threshold=1040){
  $viewport=Assert-ControlWithinWindow $w 'PageScroll'
  if($viewport.Width -ge $threshold){
    $left=Assert-ControlWithinWindow $w $leftId $false
    $right=Assert-ControlWithinWindow $w $rightId $false
    if($left.Right -ge $right.Left-4 -or $left.Left -ge $right.Left){
      throw "Expected a two-column layout: $leftId ($left), $rightId ($right), viewport=$($viewport.Width)"
    }
    Write-Host "PASS two-column layout: $leftId | $rightId; viewport=$($viewport.Width)"
  }else{
    $null=Show-Control $w $rightId $false
    $right=Assert-ControlWithinWindow $w $rightId
    $null=Show-Control $w $leftId $false
    $left=Assert-ControlWithinWindow $w $leftId
    Write-Host "PASS compact single-column fallback: $leftId | $rightId; viewport=$($viewport.Width); left=$left; right=$right"
  }
}
function Assert-AdvancedLayout($w){
  $exp=Assert-ControlWithinWindow $w 'AdvancedParameters' $false
  $scroll=Assert-ControlWithinWindow $w 'PageScroll'
  if($exp.Width -lt $scroll.Width*0.8){throw "Advanced options width $($exp.Width) is too small for viewport $($scroll.Width)"}
  Write-Host "PASS responsive advanced options width: $($exp.Width)"
}
function Invoke-Control($w,[string]$id){(Control $w $id).GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()}
function Set-Value($w,[string]$id,[string]$value){(Control $w $id).GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern).SetValue($value)}
function Value($w,[string]$id){(Control $w $id $false).GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern).Current.Value}
function Navigate($w,[string]$id){$e=Control $w $id;$pat=$null;if($e.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern,[ref]$pat)){$pat.Select()}else{$e.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()}}
function Find-ComboOption($w,$combo,[string]$name){
  $condition=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::NameProperty,$name)
  $roots=@($combo,$w)
  $desktop=[System.Windows.Automation.AutomationElement]::RootElement
  $pidCondition=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty,$p.Id)
  foreach($window in $desktop.FindAll([System.Windows.Automation.TreeScope]::Children,$pidCondition)){$roots+=@($window)}
  foreach($root in $roots){
    foreach($item in $root.FindAll([System.Windows.Automation.TreeScope]::Descendants,$condition)){
      $selection=$null
      if($item.Current.IsEnabled -and $item.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern,[ref]$selection)){
        $container=$selection.Current.SelectionContainer
        if($container -and [System.Windows.Automation.Automation]::Compare($container,$combo)){return $item}
        if($root -eq $combo -or $item.Current.ControlType -eq [System.Windows.Automation.ControlType]::ListItem){return $item}
      }
    }
  }
}
function Current-ComboSelection($element){
  $pattern=$null
  if($element.TryGetCurrentPattern([System.Windows.Automation.SelectionPattern]::Pattern,[ref]$pattern)){
    $selection=$pattern.Current.GetSelection()
    if($selection.Length){return $selection[0].Current.Name}
  }
}
function Test-ComboSelection($w,[string]$id,[string]$name){
  if($id -eq 'RemoteProtocol' -and $name -eq 'S3'){
    $fieldsReady=$true
    foreach($field in @('RemoteBucket','RemoteRegion','RemoteSessionToken')){
      $control=Find-Id $w $field
      if(!$control -or !$control.Current.IsEnabled -or $control.Current.IsOffscreen){$fieldsReady=$false;break}
    }
    if($fieldsReady){return $true}
  }
  $element=Find-Id $w $id
  return ($element -and (Current-ComboSelection $element) -eq $name)
}
function Confirm-ComboSelection($w,[string]$id,[string]$name){
  $script:comboStableSince=$null
  $null=Wait-Until {
    if(!(Test-ComboSelection $w $id $name)){
      $script:comboStableSince=$null
      return $false
    }
    $combo=Find-Id $w $id
    if($combo){
      try{
        $state=$combo.GetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern).Current.ExpandCollapseState
        if($state -ne [System.Windows.Automation.ExpandCollapseState]::Collapsed){
          $script:comboStableSince=$null
          return $false
        }
      }catch{
        # Protocol selection can rebuild the editor's UI Automation subtree.
        # S3-specific visible fields are sufficient to confirm the new state.
        if($id -ne 'RemoteProtocol' -or $name -ne 'S3'){
          $script:comboStableSince=$null
          return $false
        }
      }
    }elseif($id -ne 'RemoteProtocol' -or $name -ne 'S3'){
      $script:comboStableSince=$null
      return $false
    }
    if($null -eq $script:comboStableSince){$script:comboStableSince=[DateTime]::UtcNow}
    return ([DateTime]::UtcNow-$script:comboStableSince).TotalMilliseconds -ge 1000
  } "committed combo selection $id=$name" 8
}
function Selected-ComboName($w,[string]$id){
  $selection=(Control $w $id).GetCurrentPattern([System.Windows.Automation.SelectionPattern]::Pattern).Current.GetSelection()
  if($selection.Count -ne 1){throw "Expected a single selection in $id"}
  return $selection[0].Current.Name
}
function Choose($w,[string]$id,[string]$name){
  $choices=switch($id){
    'ImageFormat' {@('SquashFS','DwarFS','EROFS')}
    'PackCodec' {switch((Selected-ComboName $w 'ImageFormat')){'SquashFS' {@('gzip','lzo','xz','lz4','zstd')};'DwarFS' {@('null','lz4','lz4hc','zstd','lzma')};'EROFS' {@('none','lz4','lz4hc','zstd','lzma','deflate','libdeflate')}}}
    'RemoteProtocol' {@('WebDAV','S3','FTP','FTPS','SFTP','SCP')}
    'RemoteCacheMode' {if($Language -eq 'zh-CN'){@('自动','写回','直接')}else{@('Automatic','Write back','Direct')}}
    'RemoteS3Addressing' {if($Language -eq 'zh-CN'){@('路径形式（endpoint/bucket）','虚拟主机形式（bucket.endpoint）')}else{@('Path style (endpoint/bucket)','Virtual-hosted style (bucket.endpoint)')}}
    default {@()}
  }
  $index=[Array]::IndexOf([object[]]@($choices),$name)
  for($attempt=0;$attempt -lt 3;$attempt++){
    try{
      $element=Show-Control $w $id
      if(Test-ComboSelection $w $id $name){
        Confirm-ComboSelection $w $id $name
        return
      }
      if(!(Activate-TestWindow $p)){throw 'Cannot activate application for combo selection'}
      $expand=$element.GetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern)
      if($expand.Current.ExpandCollapseState -eq [System.Windows.Automation.ExpandCollapseState]::Expanded){$expand.Collapse()}
      $element.SetFocus()
      $expand.Expand()
      $null=Wait-Until {
        $current=Find-Id $w $id
        $current -and $current.GetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern).Current.ExpandCollapseState -eq [System.Windows.Automation.ExpandCollapseState]::Expanded
      } "expanded combo $id" 5
      $item=$null
      try{$item=Wait-Until {
        $current=Find-Id $w $id
        if($current){Find-ComboOption $w $current $name}
      } "combo option $name" 3}catch{}
      if($item){
        $selection=$null
        if($item.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern,[ref]$selection)){
          # WinUI list items can expose SelectionItemPattern without a
          # clickable point. Select through UI Automation, then close the
          # current popup so SelectionChanged and DropDownClosed both run.
          $selection.Select()
          $null=Wait-Until {
            $current=Find-Id $w $id
            $current -and (Current-ComboSelection $current) -eq $name
          } "selected combo option $id=$name" 5
          $current=Find-Id $w $id
          if($current){
            $currentExpand=$current.GetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern)
            if($currentExpand.Current.ExpandCollapseState -eq [System.Windows.Automation.ExpandCollapseState]::Expanded){$currentExpand.Collapse()}
          }
        }elseif($index -ge 0){
          if([WindowCapture]::ForegroundProcessId() -ne $p.Id){throw 'Combo input would target a different process'}
          [System.Windows.Forms.SendKeys]::SendWait('{HOME}'+('{DOWN}'*$index)+'{ENTER}')
        }else{throw "Cannot select combo option $name"}
      }elseif($index -ge 0){
        # Keyboard input remains a fallback when the popup does not publish
        # its list items through UI Automation.
        if([WindowCapture]::ForegroundProcessId() -ne $p.Id){throw 'Combo input would target a different process'}
        [System.Windows.Forms.SendKeys]::SendWait('{HOME}'+('{DOWN}'*$index)+'{ENTER}')
      }else{throw "Cannot find combo option $name"}
      Confirm-ComboSelection $w $id $name
      return
    }catch{
      Write-Host "Combo $id selection attempt $($attempt+1): $($_.Exception.Message)"
      if(Test-ComboSelection $w $id $name){
        Write-Host "Combo $id committed while the editor refreshed"
        return
      }
      try{
        $current=Find-Id $w $id
        if($current){$pattern=$current.GetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern);if($pattern.Current.ExpandCollapseState -eq [System.Windows.Automation.ExpandCollapseState]::Expanded){$pattern.Collapse()}}
      }catch{}
    }
  }
  if($p -and !$p.HasExited){Save-WindowScreenshot $p "combo-$id-failure"}
  throw "Cannot commit combo selection $id=$name"
}
function Items($w,[string]$id){$list=Control $w $id;$cond=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty,[System.Windows.Automation.ControlType]::ListItem);$list.FindAll([System.Windows.Automation.TreeScope]::Descendants,$cond)}
function Assert-ListTextLayout($w,[string]$listId,[string[]]$textIds){
  foreach($item in (Items $w $listId)){
    $bounds=$item.Current.BoundingRectangle
    $previousBottom=$bounds.Top
    foreach($id in $textIds){
      $element=Find-Id $item $id
      if(!$element){throw "Missing list item text: $listId / $id"}
      $rect=$element.Current.BoundingRectangle
      if($element.Current.IsOffscreen -or $rect.Width -le 0 -or $rect.Height -le 0 -or
         $rect.Left -lt $bounds.Left-1 -or $rect.Right -gt $bounds.Right+1 -or
         $rect.Top -lt $previousBottom-1 -or $rect.Bottom -gt $bounds.Bottom+1){
        throw "List item text is clipped or overlaps: $listId / $id ($rect; item $bounds)"
      }
      $previousBottom=$rect.Bottom
    }
  }
}
function Send-LiteralText([string]$value){
  $builder=New-Object System.Text.StringBuilder
  foreach($character in $value.ToCharArray()){
    if('+^%~(){}[]'.Contains([string]$character)){
      [void]$builder.Append('{').Append($character).Append('}')
    }else{[void]$builder.Append($character)}
  }
  [System.Windows.Forms.SendKeys]::SendWait($builder.ToString())
}
function Read-SavedRemoteProfiles {
  if(Test-Path -LiteralPath $remoteSettings){
    $decoded=Get-Content -LiteralPath $remoteSettings -Raw|ConvertFrom-Json
    foreach($entry in $decoded){Write-Output $entry}
  }
}
function Set-ArchivePassword($w,[string]$secret){
  $input=Control $w 'ArchivePassword'
  $pattern=$null
  if($input.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern,[ref]$pattern)){
    try{$pattern.SetValue($secret);return}catch{}
  }
  $input.SetFocus()
  [System.Windows.Forms.SendKeys]::SendWait('^a')
  Send-LiteralText $secret
}
function Find-DialogAction($w,[string]$id,[bool]$primary){
  $part=if($primary){'PrimaryButton'}else{'CloseButton'}
  $candidate=Find-Id $w ($id+$part)
  if(!$candidate){
    $dialog=Find-Id $w $id
    if($dialog){$candidate=Find-Id $dialog $part}
  }
  if($candidate -and $candidate.Current.IsEnabled -and !$candidate.Current.IsOffscreen){
    $bounds=$candidate.Current.BoundingRectangle
    if($bounds.Width -gt 0 -and $bounds.Height -gt 0){return $candidate}
  }
}
function Invoke-DialogAction($w,[string]$id,[bool]$primary,[string]$screenshot=''){
  $part=if($primary){'PrimaryButton'}else{'CloseButton'}
  $target=$id+$part
  try {
    $element=Wait-Until {Find-DialogAction $w $id $primary} "dialog button $target"
    if($screenshot){
      Save-WindowScreenshot $p $screenshot
      $element=Wait-Until {Find-DialogAction $w $id $primary} "dialog button $target after capture"
    }
    $element.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
  }catch{
    # Print only accessibility metadata, never password contents.
    $all=$w.FindAll([System.Windows.Automation.TreeScope]::Descendants,[System.Windows.Automation.Condition]::TrueCondition)
    foreach($element in $all){
      try{
        $c=$element.Current
        if($c.ControlType -eq [System.Windows.Automation.ControlType]::Button -or $c.AutomationId -like '*Dialog*'){
          Write-Host ("UIA button/dialog: id={0}; name={1}; enabled={2}; offscreen={3}" -f $c.AutomationId,$c.Name,$c.IsEnabled,$c.IsOffscreen)
        }
      }catch{}
    }
    if($p -and !$p.HasExited){Save-WindowScreenshot $p "dialog-$target-failure"}
    throw
  }
}
function Submit-ArchivePasswordDialog($dialog,[bool]$cancel=$false){
  $window=Window $p 'ArchivePassword'
  Invoke-DialogAction $window 'ArchivePasswordDialog' (!$cancel)
}
function Show-Control($w,[string]$id,[bool]$enabled=$true){
  $element=Control $w $id $enabled
  $scrollItem=$null
  if($element.TryGetCurrentPattern([System.Windows.Automation.ScrollItemPattern]::Pattern,[ref]$scrollItem)){
    $scrollItem.ScrollIntoView()
  }elseif($enabled){
    try{$element.SetFocus()}catch{}
  }
  if($id -in @('PackCodec','ImageFormat','CompressionPreset')){
    $viewport=Find-Id $w 'PageScroll'
    $scrollPattern=$null
    if($viewport -and $viewport.TryGetCurrentPattern([System.Windows.Automation.ScrollPattern]::Pattern,[ref]$scrollPattern)){
      for($i=0;$i -lt 20 -and $scrollPattern.Current.VerticallyScrollable;$i++){
        $element=Control $w $id $enabled
        $r=$element.Current.BoundingRectangle
        $v=$viewport.Current.BoundingRectangle
        if(!$element.Current.IsOffscreen -and $r.Height -ge 28 -and $r.Top -ge $v.Top+4 -and $r.Bottom -le $v.Bottom-4){break}
        $direction=if($r.Top -lt $v.Top+4){[System.Windows.Automation.ScrollAmount]::SmallDecrement}else{[System.Windows.Automation.ScrollAmount]::SmallIncrement}
        $before=$scrollPattern.Current.VerticalScrollPercent
        $scrollPattern.Scroll([System.Windows.Automation.ScrollAmount]::NoAmount,$direction)
        Start-Sleep -Milliseconds 100
        if($scrollPattern.Current.VerticalScrollPercent -eq $before){break}
      }
    }
  }
  return (Control $w $id $enabled)
}
function Set-RemoteNumber($w,[string]$id,[double]$value){
  $element=Show-Control $w $id
  $pattern=$null
  if($element.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern,[ref]$pattern)){
    $pattern.SetValue($value)
  }else{
    $condition=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty,[System.Windows.Automation.ControlType]::Edit)
    $edit=$element.FindFirst([System.Windows.Automation.TreeScope]::Descendants,$condition)
    if(!$edit){$edit=$element}
    $edit.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern).SetValue($value.ToString([Globalization.CultureInfo]::InvariantCulture))
    $edit.SetFocus()
    [System.Windows.Forms.SendKeys]::SendWait('{TAB}')
  }
}
function Read-RemoteNumber($w,[string]$id){
  $element=Control $w $id $false
  $pattern=$null
  if($element.TryGetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern,[ref]$pattern)){return $pattern.Current.Value}
  $condition=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty,[System.Windows.Automation.ControlType]::Edit)
  $edit=$element.FindFirst([System.Windows.Automation.TreeScope]::Descendants,$condition)
  if(!$edit){$edit=$element}
  return [double]$edit.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern).Current.Value
}
function Set-RemotePassword($w,[string]$id,[string]$secret){
  $element=Show-Control $w $id
  $pattern=$null
  if($element.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern,[ref]$pattern)){
    try{$pattern.SetValue($secret);return}catch{}
  }
  if(!(Activate-TestWindow $p)){throw 'Cannot activate application for password entry'}
  $element.SetFocus()
  $null=Wait-Until {
    $focused=[System.Windows.Automation.AutomationElement]::FocusedElement
    $focused -and $focused.Current.ProcessId -eq $p.Id -and
    [System.Windows.Automation.Automation]::Compare($focused,$element) -and
    [WindowCapture]::ForegroundProcessId() -eq $p.Id
  } "password field focus $id" 5
  [System.Windows.Forms.SendKeys]::SendWait('^a')
  Send-LiteralText $secret
}
function Select-RemoteProfile($w,[string]$name){
  # Navigation and dialog dismissal finish asynchronously on the UI thread.
  # Resolve the current list rather than retaining elements from an old page.
  $null=Wait-Until {
    $list=Find-Id $w 'RemoteConnections'
    if(!$list -or !$list.Current.IsEnabled){return $false}
    $condition=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty,[System.Windows.Automation.ControlType]::ListItem)
    foreach($entry in $list.FindAll([System.Windows.Automation.TreeScope]::Descendants,$condition)){
      if($entry.Current.Name.StartsWith($name+' ',[StringComparison]::Ordinal)){
        $pattern=$entry.GetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern)
        if(!$pattern.Current.IsSelected){$pattern.Select()}
        $detail=Find-Id $w 'RemoteSelectedName'
        return ($detail -and $detail.Current.Name -eq $name)
      }
    }
    return $false
  } "select connection $name"
}
function Assert-RemoteEnabled($w,[string]$id,[bool]$expected){
  $null=Wait-Until {(Control $w $id $false).Current.IsEnabled -eq $expected} "$id enabled=$expected"
}
function Remote-DialogButton($w,[string]$id,[string]$name){
  $primary=($name -in @('Discard changes','放弃修改','Remove','删除'))
  Write-Host "Confirm remote dialog $id / $name"
  $variant=if($primary){'primary'}else{'secondary'}
  Invoke-DialogAction $w $id $primary ("remote-dialog-"+$id+"-"+$variant)
  try{
    $null=Wait-Until {
      if((Find-DialogAction $w $id $true) -or (Find-DialogAction $w $id $false)){return $false}
      if($id -eq 'RemoteDiscardDialog' -and !$primary){
        $action=Find-Id $w 'RemoteCancel'
        $editor=Find-Id $w 'RemoteName'
        return ($action -and $action.Current.IsEnabled -and $editor -and $editor.Current.IsEnabled)
      }
      $action=Find-Id $w 'RemoteNew'
      $editor=Find-Id $w 'RemoteName'
      return ($action -and $action.Current.IsEnabled -and (!$editor -or $editor.Current.IsOffscreen))
    } "completed dialog action $id / $name"
  }catch{
    foreach($elementId in @($id,($id+'PrimaryButton'),($id+'CloseButton'),'RemoteNew','RemoteCancel','RemoteName','RemoteConnections','NavRemote','NavTools','StatusText')){
      try{
        $element=Find-Id $w $elementId
        if($element){Write-Host "UI state: $elementId enabled=$($element.Current.IsEnabled) offscreen=$($element.Current.IsOffscreen)"}
        else{Write-Host "UI state: $elementId absent"}
      }catch{}
    }
    try{Save-WindowScreenshot $p "remote-dialog-$id-failure"}catch{Write-Host $_.Exception.Message}
    throw
  }
}
function Expand-Remote($w,[string]$id){
  $element=Show-Control $w $id
  $pattern=$element.GetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern)
  if($pattern.Current.ExpandCollapseState -eq [System.Windows.Automation.ExpandCollapseState]::Collapsed){$pattern.Expand()}
}
function Choose-Remote($w,[string]$id,[string]$name){
  $null=Show-Control $w $id
  Choose $w $id $name
  if($id -eq 'RemoteProtocol'){
    $prefix=@{WebDAV='dav';S3='s3';FTP='ftp';FTPS='ftps';SFTP='sftp';SCP='scp'}[$name]
    $null=Wait-Until {
      $preview=Find-Id $w 'RemoteUncPreview'
      if(!(Value $w 'RemoteName')){
        $emptyPreview=if($Language -eq 'zh-CN'){'将在此处显示 UNC 路径。'}else{'The UNC path will appear here.'}
        return $preview -and $preview.Current.Name -eq $emptyPreview
      }
      $preview -and $preview.Current.Name.Contains(('\\afw$\'+$prefix+'\'))
    } "UNC preview for $name" 10
    Confirm-ComboSelection $w $id $name
  }
}
function Close-Gui {if($script:p -and !$script:p.HasExited){$script:p.CloseMainWindow()|Out-Null;if(!$script:p.WaitForExit(10000)){$script:p.Kill();throw 'GUI did not exit'}};$script:p=$null}
try{
  New-Item -ItemType Directory -Force "$root\source",(Split-Path -Parent $settings)|Out-Null
  [IO.File]::WriteAllText("$root\source\hello.txt",'native archive preview')
  [IO.File]::WriteAllText("$root\extra.txt",'second selected file')
  & $cli unc-stop;if($LASTEXITCODE){throw 'Cannot stop UNC agent'}
  [IO.File]::WriteAllText($settings,(@{Root=$root;Alias=$alias;IncludeDrives=$false;IdleSeconds=60;MaxIdleImages=8;StartAtLogin=$false;Language=$Language}|ConvertTo-Json -Compress))
  if($Suite -eq 'Remote'){
    & $cli unc-start
    if($LASTEXITCODE){throw 'Cannot start UNC agent'}
    $p=Start-Process $gui -WorkingDirectory $AppDirectory -PassThru
    $w=Window $p 'FileList'
    Assert-LargeDefaultWindow $p $w
  }else{
  $encrypted=Join-Path $root 'encrypted.zip'
  $fixture=Join-Path $PSScriptRoot '..\tests\fixtures\test_read_format_zip_traditional_encryption_data.zip.uu'
  & python -c 'import binascii,sys,pathlib; data=pathlib.Path(sys.argv[1]).read_bytes().splitlines(); pathlib.Path(sys.argv[2]).write_bytes(bytes().join(binascii.a2b_uu(line) for line in data[1:-1] if line))' $fixture $encrypted
  if($LASTEXITCODE){throw 'Cannot create encrypted GUI test archive'}
  Write-Host 'Checking encrypted ZIP fixture'
  $verify=Start-Process $cli -ArgumentList @('verify',('"'+$encrypted+'"')) -Wait -PassThru -NoNewWindow
  if($verify.ExitCode -eq 0){throw 'Encrypted fixture opened without a password'}
  $p=Start-Process $gui -ArgumentList @('--open',('"'+$encrypted+'"')) -PassThru
  $w=Window $p 'ArchivePassword'
  $dialog=Find-Id $w 'ArchivePasswordDialog'
  if(!$dialog -or !(Find-Id $dialog 'ArchivePassword')){$dialog=$w}
  $remember=(Control $w 'ArchiveRememberPassword').GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern)
  if($remember.Current.ToggleState -ne [System.Windows.Automation.ToggleState]::Off){throw 'Archive password must not persist by default'}
  Save-WindowScreenshot $p 'password-required'
  Submit-ArchivePasswordDialog $dialog $true
  $null=Wait-Until {!(Find-Id $w 'ArchivePassword')} 'password dialog cancelled'
  $verify=Start-Process $cli -ArgumentList @('verify',('"'+$encrypted+'"')) -Wait -PassThru -NoNewWindow
  if($verify.ExitCode -eq 0){throw 'Cancelled dialog saved a password'}
  Close-Gui
  $p=Start-Process $gui -ArgumentList @('--open',('"'+$encrypted+'"')) -PassThru
  $w=Window $p 'ArchivePassword'
  $dialog=Find-Id $w 'ArchivePasswordDialog'
  if(!$dialog -or !(Find-Id $dialog 'ArchivePassword')){$dialog=$w}
  Set-ArchivePassword $dialog 'incorrect'
  Submit-ArchivePasswordDialog $dialog
  $null=Wait-Until {$errorText=Find-Id $w 'ArchivePasswordError';$errorText -and ($errorText.Current.Name -match 'Incorrect password|密码错误') -and (Control $w 'ArchivePassword').Current.IsEnabled} 'incorrect password retry'
  Save-WindowScreenshot $p 'password-retry'
  Set-ArchivePassword $dialog '12345678'
  Submit-ArchivePasswordDialog $dialog
  $null=Wait-Until {foreach($item in (Items $w 'FileList')){if($item.Current.Name -like 'foo.txt*'){return $item}}} 'unlocked archive entries'
  $null=Control $w 'FileList'
  Close-Gui
  & $cli verify $encrypted
  if($LASTEXITCODE){throw 'Session password was not shared with CLI'}
  & $cli password-forget $encrypted
  if($LASTEXITCODE){throw 'Cannot remove session password'}
  & $cli unc-start
  if($LASTEXITCODE){throw 'Cannot start UNC agent for password test'}
  $unc='\\afr$\'+$alias+'\encrypted.zip'
  $existing=@(Get-Process WinArchiveFSPro -ErrorAction SilentlyContinue|ForEach-Object Id)
  $verify=Start-Process $cli -ArgumentList @('verify',('"'+$encrypted+'"')) -Wait -PassThru -NoNewWindow
  if($verify.ExitCode -eq 0){throw 'Forgotten archive password is still usable'}
  # The parent directory can advertise an archive as a directory without
  # authenticating it. Test actual member access rather than that metadata.
  $denied=$false
  try{$null=[IO.File]::ReadAllBytes($unc+'\foo.txt')}
  catch [UnauthorizedAccessException]{$denied=$true}
  catch [IO.IOException]{$denied=$true}
  if(!$denied){throw 'Locked UNC archive exposed file content before password entry'}
  $p=Wait-Until {Get-Process WinArchiveFSPro -ErrorAction SilentlyContinue|Where-Object {$_.Id -notin $existing}|Select-Object -First 1} 'automatic UNC password dialog'
  $w=Window $p 'ArchivePassword'
  $dialog=Find-Id $w 'ArchivePasswordDialog'
  if(!$dialog -or !(Find-Id $dialog 'ArchivePassword')){$dialog=$w}
  Set-ArchivePassword $dialog '12345678'
  Submit-ArchivePasswordDialog $dialog
  $null=Wait-Until {[IO.File]::Exists($unc+'\foo.txt')} 'unlocked UNC archive'
  if(!([IO.File]::ReadAllBytes($unc+'\foo.txt').Length)){throw 'Unlocked UNC archive has no data'}
  $null=Wait-Until {$p.HasExited} 'UNC password window closed'
  $p=$null
  $shell=New-Object -ComObject Shell.Application
  foreach($window in @($shell.Windows())){try{if($window.Document.Folder.Self.Path.TrimEnd('\') -eq $unc){$window.Quit()}}catch{}}
  & $cli password-forget $encrypted
  if($LASTEXITCODE){throw 'Cannot forget UNC session password'}
  & $cli unc-stop
  if($LASTEXITCODE){throw 'Cannot stop UNC agent after password test'}
  Write-Host 'PASS automatic password prompt, cancellation, incorrect password retry, session sharing and direct UNC unlock'
  # A batch continues at the encrypted member after password entry.
  $batchPlain=Join-Path $root 'batch-plain.zip'
  $batchOut=Join-Path $root 'batch-unlock'
  New-Item -ItemType Directory $batchOut|Out-Null
  & python -c "import zipfile,sys; z=zipfile.ZipFile(sys.argv[1],'w'); z.writestr('plain.txt','plain'); z.close()" $batchPlain
  if($LASTEXITCODE){throw 'Cannot create batch archive fixture'}
  $p=Start-Process $gui -ArgumentList @('--batch-extract',('"'+$batchOut+'"'),('"'+$batchPlain+'"'),('"'+$encrypted+'"')) -PassThru
  $w=Window $p 'ArchivePassword'
  if([IO.File]::ReadAllText((Join-Path $batchOut 'batch-plain.zip.extracted\plain.txt')) -ne 'plain'){throw 'Earlier batch member was not extracted'}
  $dialog=Find-Id $w 'ArchivePasswordDialog'
  if(!$dialog -or !(Find-Id $dialog 'ArchivePassword')){$dialog=$w}
  Set-ArchivePassword $dialog '12345678'
  Submit-ArchivePasswordDialog $dialog
  $null=Wait-Until {Test-Path (Join-Path $batchOut 'encrypted.zip.extracted\foo.txt')} 'batch extraction resumed'
  $null=Wait-Until {!(Find-Id $w 'ArchivePassword')} 'batch password dialog dismissed'
  Close-Gui
  & $cli password-forget $encrypted
  if($LASTEXITCODE){throw 'Cannot forget batch session password'}
  Write-Host 'PASS password-protected batch extraction'
  $p=Start-Process $gui -ArgumentList @('--pack',('"'+"$root\source"+'"'),('"'+"$root\extra.txt"+'"')) -PassThru
  $w=Window $p 'SourceList'
  Assert-LargeDefaultWindow $p $w
  $null=Wait-Until {(Items $w 'SourceList').Count -eq 2} 'two selected sources'
  $expected=if($Language -eq 'zh-CN'){'创建镜像'}else{'Create image'}
  if((Control $w 'CreateImage').Current.Name -ne $expected){throw ('Incorrect localized creation label: expected {0}; actual {1}' -f $expected,(Control $w 'CreateImage').Current.Name)}
  $oldOutput=Value $w 'PackOutput'
  Set-Value $w 'PackOutput' ''
  $null=Wait-Until {!(Control $w 'CreateImage' $false).Current.IsEnabled} 'creation disabled without output'
  Set-Value $w 'PackOutput' $oldOutput
  $null=Control $w 'CreateImage'
  $images=@()
  foreach($format in @('SquashFS','DwarFS','EROFS')){
    Choose $w 'ImageFormat' $format
    $image=Join-Path $root ('gui.'+$format.ToLowerInvariant())
    Set-Value $w 'PackOutput' $image
    if($format -eq 'SquashFS'){
      $advanced=(Control $w 'AdvancedParameters').GetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern)
      $advanced.Expand()
      (Control $w 'OverridePreset').GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern).Toggle()
      Choose $w 'PackCodec' 'xz'
      Choose $w 'PackCodec' 'gzip'
      $null=Show-Control $w 'AdvancedParameters'
      Save-WindowScreenshot $p 'create-SquashFS-advanced'
      Assert-AdvancedLayout $w
      Save-WindowScreenshot $p 'create-advanced-compact' 820 560
      $null=Assert-ControlWithinWindow $w 'CreateImage'
      Save-WindowScreenshot $p 'create-advanced-restored'
      $advanced.Collapse()
    }
    Save-WindowScreenshot $p ('create-'+$format)
    $button=Control $w 'CreateImage';if($button.Current.IsOffscreen){throw 'Creation button is offscreen'}
    Invoke-Control $w 'CreateImage'
    $null=Wait-Until {Test-Path $image} "create $format" 180
    $null=Control $w 'CreateImage'
    & $cli verify $image;if($LASTEXITCODE){throw "Invalid GUI-created $format"}
    if($format -eq 'SquashFS'){
      $info=& $cli info $image
      if($LASTEXITCODE -or $info -notmatch '^SquashFS gzip '){throw "Codec switch failed: $info"}
    }
    $images+=$image
  }
  $batch=Join-Path $root 'batch'
  New-Item -ItemType Directory $batch|Out-Null
  Choose $w 'ImageFormat' 'SquashFS'
  (Control $w 'SeparateArchives').GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern).Toggle()
  Set-Value $w 'PackOutput' $batch
  Invoke-Control $w 'CreateImage'
  $null=Wait-Until {(Test-Path "$batch\source.squashfs") -and (Test-Path "$batch\extra.txt.squashfs")} 'separate archive creation' 180
  $null=Control $w 'CreateImage'
  foreach($created in @("$batch\source.squashfs","$batch\extra.txt.squashfs")){
    & $cli verify $created;if($LASTEXITCODE){throw "Invalid batch-created image: $created"}
  }
  Save-WindowScreenshot $p 'batch-create'
  Close-Gui
  $image=$images[0]
  $p=Start-Process $gui -ArgumentList @('--open',('"'+$image+'"')) -PassThru
  $w=Window $p 'FileList'
  Assert-WindowDpiAwareness $p
  $null=Control $w 'FileList'
  Set-Value $w 'FileFilter' 'hello.txt'
  if(!(Activate-TestWindow $p)){throw 'Cannot activate browser search'}
  (Control $w 'FileFilter').SetFocus()
  [System.Windows.Forms.SendKeys]::SendWait('{ENTER}')
  $null=Wait-Until {foreach($item in (Items $w 'FileList')){if($item.Current.Name -like '*hello.txt*'){return $item}}} 'recursive file search'
  $searchStatus=if($Language -eq 'zh-CN'){'1 个搜索结果'}else{'1 result'}
  $null=Wait-Until {(Control $w 'StatusText' $false).Current.Name -eq $searchStatus} 'localized search result count'
  Save-WindowScreenshot $p 'search-subfolders'
  Set-Value $w 'FileFilter' ''
  $readyStatus=if($Language -eq 'zh-CN'){'就绪'}else{'Ready'}
  $null=Wait-Until {(Control $w 'StatusText' $false).Current.Name -eq $readyStatus} 'browser status after clearing search'
  foreach($id in @('BrowserClose','BrowserVerify','BrowserExtractAll','BrowserOpenUnc','BrowserCopyUnc','BrowserMount')) {
    Assert-BrowserMenuEnabled $w $id $true
  }
  Assert-BrowserMenuEnabled $w 'BrowserExtractSelected' $false
  if((Control $w 'UpDirectory' $false).Current.IsEnabled){throw 'Root navigation unexpectedly enabled'}
  $entry=Wait-Until {foreach($item in (Items $w 'FileList')){if($item.Current.Name -like 'extra.txt*'){return $item}}} 'file list entry'
  if(!(Activate-TestWindow $p)){throw 'Cannot activate application for file-item context menu'}
  $entryBounds=$entry.Current.BoundingRectangle
  [WindowCapture]::RightClick([int](($entryBounds.Left+$entryBounds.Right)/2),[int](($entryBounds.Top+$entryBounds.Bottom)/2))
  $menuItem=Wait-Until {
    $desktop=[System.Windows.Automation.AutomationElement]::RootElement
    $processCondition=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty,$p.Id)
    foreach($window in $desktop.FindAll([System.Windows.Automation.TreeScope]::Children,$processCondition)){
      $element=Find-Id $window 'BrowserExtractSelected'
      if($element -and !$element.Current.IsOffscreen){return $element}
    }
  } 'selected-file browser context menu'
  if(!$menuItem.Current.IsEnabled){throw 'Right-clicked file did not enable Extract selected'}
  Save-WindowScreenshot $p 'browser-context-menu'
  [System.Windows.Forms.SendKeys]::SendWait('{ESC}')
  $null=Wait-Until {$entry.GetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern).Current.IsSelected} 'right-click selected file'
  $null=Wait-Until {(Value $w 'FilePreview') -like '*second selected file*'} 'file preview'
  Save-WindowScreenshot $p 'browser-preview'
  if((Control $w 'FilePreview' $false).Current.IsOffscreen){throw 'Preview is offscreen at the default desktop resolution'}
  Save-WindowScreenshot $p 'browser-compact' 820 560
  foreach($id in @('ArchivePath','FileFilter','FileList')){$null=Assert-ControlWithinWindow $w $id}
  Save-WindowScreenshot $p 'browser-restored'
  Assert-TwoColumnLayout $w 'FileList' 'FilePreview' 1100
  $browserScroll=(Control $w 'PageScroll').GetCurrentPattern([System.Windows.Automation.ScrollPattern]::Pattern)
  if($browserScroll.Current.VerticallyScrollable){$browserScroll.SetScrollPercent(-1,0)}
  $screenIndex=0
  $observedDpi=@()
  $observedDisplays=@()
  foreach($screen in [System.Windows.Forms.Screen]::AllScreens){
    Save-WindowScreenshot $p "browser-display-$screenIndex" 1200 780 $screen
    Assert-WindowDpiAwareness $p
    $p.Refresh()
    $actualScreen=[System.Windows.Forms.Screen]::FromHandle($p.MainWindowHandle)
    if($actualScreen.DeviceName -ne $screen.DeviceName){throw "Window did not move to $($screen.DeviceName)"}
    $observedDpi+= [WindowCapture]::GetDpiForWindow($p.MainWindowHandle)
    $observedDisplays+= $actualScreen.DeviceName
    foreach($id in @('ArchivePath','FileFilter','FileList')){
      $null=Show-Control $w $id $false
      if((Control $w $id $false).Current.IsOffscreen){throw "Monitor transition hid $id"}
    }
    $screenIndex++
  }
  if($RequireMixedDpi -and (@($observedDisplays | Sort-Object -Unique).Count -lt 2 -or @($observedDpi | Sort-Object -Unique).Count -lt 2)){
    throw 'Mixed-DPI validation requires two distinct monitors with different scaling factors'
  }
  Write-Host "PASS monitor transitions: $($observedDisplays -join ', '); DPI: $($observedDpi -join ', ')"
  Save-WindowScreenshot $p 'browser-primary'
  Assert-BrowserMenuEnabled $w 'BrowserMount' $true
  $summary=(Control $w 'ImageSummary' $false).Current.Name
  if($summary.Contains($root)){throw 'Archive summary exposes the full source path instead of a compact file identity'}
  if($summary -notlike (([IO.Path]::GetFileName($image))+' *')){throw "Archive summary does not start with the file name: $summary"}
  $before=@([IO.DriveInfo]::GetDrives().Name)
  Invoke-BrowserMenu $w 'BrowserMount'
  $drive=Wait-Until {foreach($d in [IO.DriveInfo]::GetDrives()){if($d.Name -notin $before -and [IO.File]::Exists($d.Name+'extra.txt')){return $d.Name}}} 'mounted drive'
  if([IO.File]::ReadAllText($drive+'extra.txt') -ne 'second selected file'){throw 'Wrong mount data'}
  Navigate $w 'NavMount'
  $item=Wait-Until {foreach($i in (Items $w 'MountedList')){return $i}} 'mounted image list'
  $item.GetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern).Select()
  $mountBounds=Assert-ControlWithinWindow $w 'MountedList'
  if($mountBounds.Height -gt 180){throw "Mounted image list wastes vertical space for one item: $($mountBounds.Height)"}
  Save-WindowScreenshot $p 'mounted'
  Assert-TwoColumnLayout $w 'MountedList' 'DriveChoice'
  Assert-ListTextLayout $w 'MountedList' @('MountedDrive','MountedSource')
  Save-WindowScreenshot $p 'mounted-compact' 820 560
  Assert-ListTextLayout $w 'MountedList' @('MountedDrive','MountedSource')
  foreach($id in @('MountOtherImage','OpenMountedImage','UnmountImage')){$null=Show-Control $w $id;$null=Assert-ControlWithinWindow $w $id}
  Save-WindowScreenshot $p 'mounted-restored'
  Assert-ListTextLayout $w 'MountedList' @('MountedDrive','MountedSource')
  Invoke-Control $w 'UnmountImage'
  $null=Wait-Until {!([IO.Directory]::Exists($drive))} 'eject drive'
  $null=Show-Control $w 'MountEmpty' $false # final UI validation
  $null=Wait-Until {
    $empty=Find-Id $w 'MountEmpty'
    $list=Find-Id $w 'MountedList'
    $mount=Find-Id $w 'MountOtherImage'
    $open=Find-Id $w 'OpenMountedImage'
    $eject=Find-Id $w 'UnmountImage'
    $empty -and !$empty.Current.IsOffscreen -and $mount -and $mount.Current.IsEnabled -and
      $open -and !$open.Current.IsEnabled -and $eject -and !$eject.Current.IsEnabled -and
      (!$list -or $list.Current.IsOffscreen)
  } 'empty mounted archive view after eject'
  Save-WindowScreenshot $p 'mount-empty'
  Navigate $w 'NavTools'
  Save-WindowScreenshot $p 'settings-light'
  $null=Assert-ControlWithinWindow $w 'ExplorerIntegrationDescription'
  Save-WindowScreenshot $p 'settings-compact' 820 560
  $null=Assert-ControlWithinWindow $w 'ExplorerIntegrationDescription'
  Save-WindowScreenshot $p 'settings-restored'
  Invoke-Control $w 'ThemeDark'
  $null=Wait-Until {(Get-Content $settings -Raw|ConvertFrom-Json).Theme -eq 'dark'} 'dark theme preference'
  Navigate $w 'NavBrowse'
  Save-WindowScreenshot $p 'browser-dark'
  Navigate $w 'NavUnc'
  $scroll=(Control $w 'PageScroll').GetCurrentPattern([System.Windows.Automation.ScrollPattern]::Pattern)
  if($scroll.Current.VerticallyScrollable){$scroll.SetScrollPercent(-1,0)}
  Assert-TwoColumnLayout $w 'UncStatus' 'UncRoot'
  $editor=Control $w 'ExtraShareEditor'
  $editor.GetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern).Expand()
  foreach($id in @('ExtraShareName','ExtraSharePath','AddExtraShare')){
    $element=Control $w $id $false
    $scrollItem=$null
    if($element.TryGetCurrentPattern([System.Windows.Automation.ScrollItemPattern]::Pattern,[ref]$scrollItem)){$scrollItem.ScrollIntoView()}
  }
  Set-Value $w 'ExtraShareName' 'ui-extra'
  Set-Value $w 'ExtraSharePath' $root
  $null=Wait-Until {(Value $w 'ExtraShareName') -eq 'ui-extra' -and (Value $w 'ExtraSharePath') -eq $root} 'entered directory alias values'
  $add=Control $w 'AddExtraShare'
  $add.SetFocus()
  Invoke-Control $w 'AddExtraShare'
  try {
    $null=Wait-Until {(Value $w 'ExtraShareName') -eq '' -and (Value $w 'ExtraSharePath') -eq ''} 'directory alias added'
  } catch {
    Save-WindowScreenshot $p 'alias-add-error'
    throw "Directory alias addition failed: $((Control $w 'StatusText' $false).Current.Name)"
  }
  Save-WindowScreenshot $p 'unc-alias-editor'
  Save-WindowScreenshot $p 'unc-compact' 820 560
  foreach($id in @('ApplyUnc','StartUnc','StopUnc')){$null=Show-Control $w $id;$null=Assert-ControlWithinWindow $w $id}
  Save-WindowScreenshot $p 'unc-restored'
  Invoke-Control $w 'ApplyUnc'
  try {
    $null=Wait-Until {@((Get-Content $settings -Raw|ConvertFrom-Json).ExtraShares|Where-Object {$_.Alias -eq 'ui-extra' -and $_.Root -eq $root}).Count -eq 1} 'saved additional share'
  } catch {
    Save-WindowScreenshot $p 'alias-save-error'
    throw "Directory alias save failed: $((Control $w 'StatusText' $false).Current.Name)"
  }
  $editor.GetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern).Collapse()
  $null=Control $w 'PageScroll'
  if($scroll.Current.VerticallyScrollable){$scroll.SetScrollPercent(-1,0)}
  Invoke-Control $w 'StartUnc'
  $unc='\\afr$\'+$alias+'\'+[IO.Path]::GetFileName($image)
  $null=Wait-Until {[IO.File]::Exists($unc+'\extra.txt')} 'UNC start'
  if([IO.File]::ReadAllText($unc+'\extra.txt') -ne 'second selected file'){throw 'Wrong UNC file data'}
  $extraUnc='\\afr$\ui-extra\'+[IO.Path]::GetFileName($image)+'\extra.txt'
  if([IO.File]::ReadAllText($extraUnc) -ne 'second selected file'){throw 'Wrong additional alias data'}
  Save-WindowScreenshot $p 'unc-dark'
  foreach($id in @('UncImagePath','OpenUnc','CopyUnc','ApplyUnc','StartUnc','StopUnc')){
    $null=Show-Control $w $id $false
    $null=Assert-ControlWithinWindow $w $id
  }
  Invoke-Control $w 'StopUnc'
  $null=Wait-Until {!([IO.Directory]::Exists($unc))} 'UNC stop'
  Invoke-Control $w 'StartUnc'
  $null=Wait-Until {[IO.File]::Exists($unc+'\extra.txt')} 'UNC restart'
  Navigate $w 'NavDevices'
  $null=Control $w 'RefreshDevices'
  foreach($id in @('DeviceMtp','DeviceAdb','DeviceAdbRoot','AdbPort','OpenProgress','DeviceList','OpenMtp','OpenAdb','OpenAdbRoot','ApplyDevices')){
    $null=Control $w $id $false
  }
  $deviceRootLabels=if($Language -eq 'zh-CN'){@{OpenMtp='打开 MTP 文件';OpenAdb='打开 ADB 文件';OpenAdbRoot='打开 ADB Root 文件'}}else{@{OpenMtp='Open MTP files';OpenAdb='Open ADB files';OpenAdbRoot='Open ADB Root files'}}
  foreach($id in @('OpenMtp','OpenAdb','OpenAdbRoot')){
    if((Control $w $id $false).Current.Name -ne $deviceRootLabels[$id]){throw "Device root action has an unclear label: $id"}
  }
  Save-WindowScreenshot $p 'devices'
  Assert-TwoColumnLayout $w 'DeviceList' 'DeviceMtp'
  Save-WindowScreenshot $p 'devices-compact' 820 560
  foreach($id in @('RefreshDevices','OpenDevice','ApplyDevices')){$null=Show-Control $w $id;$null=Assert-ControlWithinWindow $w $id}
  Save-WindowScreenshot $p 'devices-restored'
  }
  if($Suite -ne 'Archive'){
  Navigate $w 'NavRemote'
  $null=Control $w 'RemoteNew'
  if(Find-Id $w 'RemoteName'){throw 'Connection editor opened without an explicit edit action'}
  $remoteName='ui-remote-'+[guid]::NewGuid().ToString('N').Substring(0,8)
  $s3Name='ui-s3-'+[guid]::NewGuid().ToString('N').Substring(0,8)
  $remotePassword='ui-test-'+[guid]::NewGuid().ToString('N')
  $s3Ready=Join-Path $root 's3-test.json'
  $s3Script=(Resolve-Path (Join-Path $PSScriptRoot '../tests/remote_servers.py')).Path
  $s3Server=Start-Process python -ArgumentList @(('"'+$s3Script+'"'),'--serve-s3',('"'+$s3Ready+'"')) -WindowStyle Hidden -PassThru
  $s3Config=Wait-Until {
    if(Test-Path $s3Ready){Get-Content $s3Ready -Raw|ConvertFrom-Json}
  } 'S3 fixture credentials' 60
  $s3Secret=$s3Config.secret_key
  $s3Token=$s3Config.session_token
  $portFile=Join-Path $root 'dav-port.txt'
  $serverScript=(Resolve-Path (Join-Path $PSScriptRoot '../tests/remote_webdav.py')).Path
  $remoteServer=Start-Process python -ArgumentList @(('"' + $serverScript + '"'),'--serve',('"' + $portFile + '"'),$remotePassword) -WindowStyle Hidden -PassThru
  $remotePort=Wait-Until {
    if(Test-Path -LiteralPath $portFile){
      $port=0
      if([int]::TryParse((Get-Content -LiteralPath $portFile -Raw),[ref]$port) -and $port -ge 1 -and $port -le 65535){return $port}
    }
  } 'WebDAV test server port'
  $remoteEndpoint='http://127.0.0.1:'+$remotePort
  $writeback=if($Language -eq 'zh-CN'){'写回'}else{'Write back'}
  $automatic=if($Language -eq 'zh-CN'){'自动'}else{'Automatic'}
  $direct=if($Language -eq 'zh-CN'){'直接'}else{'Direct'}
  $pathStyle=if($Language -eq 'zh-CN'){'路径形式（endpoint/bucket）'}else{'Path style (endpoint/bucket)'}
  $keep=if($Language -eq 'zh-CN'){'继续编辑'}else{'Keep editing'}
  $discard=if($Language -eq 'zh-CN'){'放弃修改'}else{'Discard changes'}
  $removeLabel=if($Language -eq 'zh-CN'){'删除'}else{'Remove'}
  $cancelLabel=if($Language -eq 'zh-CN'){'取消'}else{'Cancel'}
  $expectedComplete=if($Language -eq 'zh-CN'){'已完成'}else{'Completed'}
  Invoke-Control $w 'RemoteNew'
  Assert-RemoteEnabled $w 'RemoteSave' $false
  Assert-RemoteEnabled $w 'RemoteTest' $false
  Set-Value $w 'RemoteName' $remoteName
  Set-Value $w 'RemoteEndpoint' 'invalid-endpoint'
  Assert-RemoteEnabled $w 'RemoteSave' $false
  Set-Value $w 'RemoteEndpoint' $remoteEndpoint
  Set-Value $w 'RemoteRoot' '/dav/'
  Set-Value $w 'RemoteUser' 'ui'
  Set-RemotePassword $w 'RemoteSecret' $remotePassword
  Choose-Remote $w 'RemoteCacheMode' $writeback
  Set-RemoteNumber $w 'RemoteCacheMiB' 17
  Set-RemoteNumber $w 'RemoteReadCacheMiB' 0
  Set-RemoteNumber $w 'RemoteMetadataSeconds' 0
  # Commit the final NumberBox edit before reading the profile for the test.
  (Control $w 'RemoteTest').SetFocus()
  $null=Wait-Until {
    (Read-RemoteNumber $w 'RemoteCacheMiB') -eq 17 -and
    (Read-RemoteNumber $w 'RemoteReadCacheMiB') -eq 0 -and
    (Read-RemoteNumber $w 'RemoteMetadataSeconds') -eq 0 -and
    (Test-ComboSelection $w 'RemoteCacheMode' $writeback)
  } 'committed WebDAV cache settings'
  try{
    Invoke-Control $w 'RemoteTest'
    $null=Wait-Until {
      (Control $w 'RemoteTest' $false).Current.IsEnabled -and
      (Control $w 'StatusText' $false).Current.Name -eq $expectedComplete -and
      (Control $w 'RemoteTestStatus' $false).Current.Name -match 'Connection successful|连接成功'
    } 'successful WebDAV directory access'
  }catch{
    foreach($id in @('RemoteTest','RemoteTestStatus','StatusText','RemoteSave')){
      try{
        $control=Find-Id $w $id
        if($control){
          $description=$control.Current.Name.Replace($remotePassword,'[redacted]')
          Write-Host "WebDAV UI: $id enabled=$($control.Current.IsEnabled) name=$description"
        }
      }catch{}
    }
    $remoteServer.Refresh()
    Write-Host "WebDAV fixture running=$(!$remoteServer.HasExited)"
    try{Save-WindowScreenshot $p 'remote-webdav-test-failure'}catch{Write-Host 'WebDAV failure screenshot unavailable'}
    throw
  }
  Save-WindowScreenshot $p 'remote-webdav-editor'
  Assert-TwoColumnLayout $w 'RemoteEndpoint' 'RemoteCacheMode'
  Save-WindowScreenshot $p 'remote-editor-compact' 820 560
  foreach($id in @('RemoteSave','RemoteTest','RemoteCancel')){$null=Assert-ControlWithinWindow $w $id}
  $feedback=Assert-ControlWithinWindow $w 'RemoteTestStatus'
  $viewport=Assert-ControlWithinWindow $w 'PageScroll'
  if($feedback.Top -lt $viewport.Top-3 -or $feedback.Bottom -gt $viewport.Bottom+3){throw 'Remote connection feedback is outside the scrollable form'}
  Save-WindowScreenshot $p 'remote-editor-restored'
  Invoke-Control $w 'RemoteSave'
  $null=Wait-Until {
    if(Test-Path $remoteSettings){
      $row=@(Read-SavedRemoteProfiles|Where-Object {$_.name -eq $remoteName})
      $row.Count -eq 1 -and $row[0].cache_mode -eq 'writeback' -and $row[0].root -eq '/dav' -and
      $row[0].cache_mib -eq 17 -and $row[0].read_cache_mib -eq 0 -and $row[0].metadata_seconds -eq 0
    }
  } 'saved WebDAV connection and independent cache settings'
  Select-RemoteProfile $w $remoteName
  $stored=Get-Content $remoteSettings -Raw
  if($stored.Contains($remotePassword)){throw 'Remote password persisted in plaintext'}
  $remotePath='\\afw$\dav\'+$remoteName
  if((Value $w 'RemoteUncPath') -ne $remotePath){throw 'Incorrect saved UNC path'}
  $null=Wait-Until {[IO.File]::Exists($remotePath+'\a.txt')} 'saved connection mounted'
  if([IO.File]::ReadAllText($remotePath+'\a.txt') -ne '0123456789'){throw 'Saved credential or mounted remote data incorrect'}
  if(![IO.Directory]::Exists('\\afw$\root\dav\'+$remoteName)){throw 'Missing remote connection in unified namespace'}
  & $cli remote-copy dav $remoteName /a.txt /copied.txt
  if($LASTEXITCODE -or [IO.File]::ReadAllText($remotePath+'\copied.txt') -ne '0123456789'){throw 'Mounted server-side copy failed'}
  Invoke-Control $w 'RemoteNew'
  Set-Value $w 'RemoteName' ($remoteName.ToUpperInvariant())
  Set-Value $w 'RemoteEndpoint' $remoteEndpoint
  Assert-RemoteEnabled $w 'RemoteSave' $false
  Choose-Remote $w 'RemoteProtocol' 'S3'
  $null=Control $w 'RemoteBucket'
  $null=Control $w 'RemoteRegion'
  $null=Control $w 'RemoteSessionToken'
  $null=Control $w 'RemoteS3Addressing'
  $null=Control $w 'RemoteS3MultipartThresholdMiB'
  $null=Control $w 'RemoteS3PartMiB'
  Set-Value $w 'RemoteName' $s3Name
  Set-Value $w 'RemoteRegion' 'cn-north-1'
  $null=Show-Control $w 'RemoteAwsEndpoint'
  Invoke-Control $w 'RemoteAwsEndpoint'
  if((Value $w 'RemoteEndpoint') -ne 'https://s3.cn-north-1.amazonaws.com.cn'){throw 'Incorrect AWS China endpoint'}
  Set-Value $w 'RemoteEndpoint' 'http://127.0.0.1:1'
  Assert-RemoteEnabled $w 'RemoteSave' $false
  Set-Value $w 'RemoteBucket' 'ui-test-bucket'
  Set-Value $w 'RemoteRegion' ''
  Choose-Remote $w 'RemoteS3Addressing' $pathStyle
  Set-RemoteNumber $w 'RemoteS3MultipartThresholdMiB' 5
  Set-RemoteNumber $w 'RemoteS3PartMiB' 5
  Set-Value $w 'RemoteRoot' 'documents/projects/'
  Set-Value $w 'RemoteUser' $s3Config.access_key
  Set-RemotePassword $w 'RemoteSecret' $s3Secret
  Set-RemotePassword $w 'RemoteSessionToken' $s3Token
  Choose-Remote $w 'RemoteCacheMode' $direct
  Assert-RemoteEnabled $w 'RemoteCacheMiB' $false
  Choose-Remote $w 'RemoteCacheMode' $automatic
  Assert-RemoteEnabled $w 'RemoteCacheMiB' $true
  $readOnly=Show-Control $w 'RemoteReadOnly'
  $toggle=$readOnly.GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern)
  $toggle.Toggle()
  Assert-RemoteEnabled $w 'RemoteCacheMode' $false
  Assert-RemoteEnabled $w 'RemoteCacheMiB' $false
  Assert-RemoteEnabled $w 'RemoteReadCacheMiB' $true
  $readOnlyPrefix='\\afr$\s3\'
  try{
    $null=Wait-Until {(Control $w 'RemoteUncPreview').Current.Name.Contains($readOnlyPrefix)} 'read-only UNC preview' 10
  }catch{
    $actual=(Control $w 'RemoteUncPreview').Current.Name
    throw ('Read-only connection did not use afr$: '+$actual)
  }
  $toggle.Toggle()
  Assert-RemoteEnabled $w 'RemoteCacheMode' $true
  $writablePrefix='\\afw$\s3\'
  try{
    $null=Wait-Until {(Control $w 'RemoteUncPreview').Current.Name.Contains($writablePrefix)} 'writable UNC preview' 10
  }catch{
    $actual=(Control $w 'RemoteUncPreview').Current.Name
    throw ('Writable connection did not use afw$: '+$actual)
  }
  Set-RemoteNumber $w 'RemoteCacheMiB' 43
  Set-RemoteNumber $w 'RemoteReadCacheMiB' 8
  Set-RemoteNumber $w 'RemoteMetadataSeconds' 23
  $null=Show-Control $w 'RemoteName'
  Save-WindowScreenshot $p 'remote-s3-editor'
  $null=Show-Control $w 'RemoteCacheMiB'
  Save-WindowScreenshot $p 'remote-s3-cache'
  # A failed test is non-destructive and does not prevent saving a valid configuration.
  Invoke-Control $w 'RemoteTest'
  $null=Wait-Until {(Control $w 'RemoteTest' $false).Current.IsEnabled -and
    (Control $w 'RemoteTestStatus' $false).Current.Name -notmatch '^Testing directory access|^正在测试目录访问' -and
    (Control $w 'RemoteTestStatus' $false).Current.Name -ne ''} 'failed connection test result'
  if((Control $w 'StatusText' $false).Current.Name -eq $expectedComplete){throw 'Unreachable S3 endpoint unexpectedly passed the connection test'}
  Set-Value $w 'RemoteEndpoint' $s3Config.endpoint
  Invoke-Control $w 'RemoteTest'
  try{
    $null=Wait-Until {(Control $w 'RemoteTest' $false).Current.IsEnabled -and
      (Control $w 'RemoteTestStatus' $false).Current.Name -match 'Connection successful|连接成功'} 'S3 session credentials connection test'
  }catch{
    Write-Host ("S3 test result: "+(Control $w 'RemoteTestStatus' $false).Current.Name)
    Save-WindowScreenshot $p 'remote-s3-test-failure'
    throw
  }
  Save-WindowScreenshot $p 'remote-s3-connected'
  Invoke-Control $w 'RemoteSave'
  try{
    $null=Wait-Until {
      $rows=@(Read-SavedRemoteProfiles)
      $s3=@($rows|Where-Object {$_.name -eq $s3Name})
      $dav=@($rows|Where-Object {$_.name -eq $remoteName})
      $s3.Count -eq 1 -and $dav.Count -eq 1 -and $s3[0].protocol -eq 's3' -and $s3[0].root -eq '/documents/projects' -and
      $s3[0].bucket -eq 'ui-test-bucket' -and $s3[0].region -eq '' -and !$s3[0].s3_virtual_host -and
      $s3[0].s3_multipart_threshold_mib -eq 5 -and $s3[0].s3_part_mib -eq 5 -and $s3[0].cache_mode -eq 'auto' -and
      $s3[0].cache_mib -eq 43 -and $s3[0].read_cache_mib -eq 8 -and $s3[0].metadata_seconds -eq 23 -and
      $dav[0].cache_mode -eq 'writeback' -and $dav[0].cache_mib -eq 17 -and $dav[0].read_cache_mib -eq 0
    } 'S3 configuration and separate per-connection caches'
  }catch{
    Read-SavedRemoteProfiles|Select-Object name,protocol,root,bucket,region,s3_virtual_host,s3_multipart_threshold_mib,s3_part_mib,cache_mode,cache_mib,read_cache_mib,metadata_seconds|Format-Table|Out-String|Write-Host
    Write-Host ("Save status: "+(Control $w 'StatusText' $false).Current.Name)
    Save-WindowScreenshot $p 'remote-save-failure'
    throw
  }
  $stored=Get-Content $remoteSettings -Raw
  if($stored.Contains($s3Secret) -or $stored.Contains($s3Token)){throw 'S3 credentials persisted in plaintext'}
  Select-RemoteProfile $w $s3Name
  if((Value $w 'RemoteUncPath') -ne ('\\afw$\s3\'+$s3Name)){throw 'Incorrect saved S3 UNC path'}
  $s3Path='\\afw$\s3\'+$s3Name
  $null=Wait-Until {[IO.File]::Exists($s3Path+'\sample.txt')} 'S3 profile mounted from GUI'
  if([IO.File]::ReadAllText($s3Path+'\sample.txt') -ne 'S3 remote UI test'){throw 'Incorrect S3 mounted content'}
  [IO.File]::WriteAllText($s3Path+'\ui-write.txt','written through GUI profile')
  if([IO.File]::ReadAllText($s3Path+'\ui-write.txt') -ne 'written through GUI profile'){throw 'S3 GUI profile write failed'}
  [IO.File]::Delete($s3Path+'\ui-write.txt')
  Write-Host 'PASS S3 configuration, session credentials, mounted read and write'
  Save-WindowScreenshot $p 'remote-connections-overview'
  Assert-TwoColumnLayout $w 'RemoteConnections' 'RemoteSelectedName'
  Assert-ListTextLayout $w 'RemoteConnections' @('RemoteConnectionName','RemoteConnectionEndpoint')
  Save-WindowScreenshot $p 'remote-overview-compact' 820 560
  Assert-ListTextLayout $w 'RemoteConnections' @('RemoteConnectionName','RemoteConnectionEndpoint')
  Save-WindowScreenshot $p 'remote-overview-restored'
  Assert-ListTextLayout $w 'RemoteConnections' @('RemoteConnectionName','RemoteConnectionEndpoint')
  Invoke-Control $w 'RemoteEdit'
  Assert-RemoteEnabled $w 'RemoteProtocol' $false
  if((Value $w 'RemoteBucket') -ne 'ui-test-bucket'){throw 'S3 bucket not restored'}
  if((Value $w 'RemoteRegion') -ne ''){throw 'Optional S3 signing region was not restored'}
  if((Read-RemoteNumber $w 'RemoteS3MultipartThresholdMiB') -ne 5 -or (Read-RemoteNumber $w 'RemoteS3PartMiB') -ne 5){throw 'S3 multipart controls did not restore saved values'}
  if((Read-RemoteNumber $w 'RemoteCacheMiB') -ne 43 -or (Read-RemoteNumber $w 'RemoteReadCacheMiB') -ne 8 -or (Read-RemoteNumber $w 'RemoteMetadataSeconds') -ne 23){throw 'S3 cache controls did not restore saved values'}
  Set-Value $w 'RemoteBucket' 'discarded-bucket'
  Navigate $w 'NavTools'
  Remote-DialogButton $w 'RemoteDiscardDialog' $keep
  $null=Wait-Until {(Value $w 'RemoteBucket') -eq 'discarded-bucket'} 'unsaved edit preserved'
  Invoke-Control $w 'RemoteCancel'
  Remote-DialogButton $w 'RemoteDiscardDialog' $discard
  Select-RemoteProfile $w $s3Name
  Invoke-Control $w 'RemoteEdit'
  if((Value $w 'RemoteBucket') -ne 'ui-test-bucket'){throw 'Discard changed saved S3 bucket'}
  Invoke-Control $w 'RemoteCancel'
  Select-RemoteProfile $w $s3Name
  Invoke-Control $w 'RemoteRemove'
  Remote-DialogButton $w 'RemoteRemoveDialog' $cancelLabel
  Select-RemoteProfile $w $s3Name
  Invoke-Control $w 'RemoteRemove'
  Remote-DialogButton $w 'RemoteRemoveDialog' $removeLabel
  $null=Wait-Until {@(Read-SavedRemoteProfiles|Where-Object {$_.name -eq $s3Name}).Count -eq 0} 'removed S3 connection'
  Select-RemoteProfile $w $remoteName
  Invoke-Control $w 'RemoteEdit'
  if((Value $w 'RemoteName') -ne $remoteName){throw 'Incorrect selected WebDAV connection'}
  if((Value $w 'RemoteEndpoint') -ne $remoteEndpoint){throw 'WebDAV connection settings changed when editing S3'}
  if((Read-RemoteNumber $w 'RemoteCacheMiB') -ne 17 -or (Read-RemoteNumber $w 'RemoteReadCacheMiB') -ne 0 -or (Read-RemoteNumber $w 'RemoteMetadataSeconds') -ne 0){throw 'WebDAV cache controls did not restore independent values'}
  Invoke-Control $w 'RemoteCancel'
  Invoke-Control $w 'RemoteNew'
  foreach($protocol in @('FTP','FTPS','SFTP','SCP')){
    Choose-Remote $w 'RemoteProtocol' $protocol
    Expand-Remote $w 'RemoteAdvanced'
    if($protocol -eq 'FTPS'){$null=Show-Control $w 'RemoteImplicitTls'}
    if($protocol -in @('SFTP','SCP')){
      $null=Control $w 'RemoteHostKey'
      $null=Control $w 'RemotePrivateKey'
      $null=Control $w 'RemoteShellRoot' $false
    }
    if($protocol -eq 'SCP'){$null=Show-Control $w 'RemoteSudo'}
  }
  Save-WindowScreenshot $p 'remote-ssh-options'
  Invoke-Control $w 'RemoteCancel'
  Remote-DialogButton $w 'RemoteDiscardDialog' $discard
  Select-RemoteProfile $w $remoteName
  Invoke-Control $w 'RemoteRemove'
  Remote-DialogButton $w 'RemoteRemoveDialog' $removeLabel
  $null=Wait-Until {@(Read-SavedRemoteProfiles|Where-Object {$_.name -eq $remoteName}).Count -eq 0} 'removed WebDAV connection'
  $null=Wait-Until {!([IO.Directory]::Exists($remotePath))} 'removed mounted profile'
  Write-Host 'PASS remote overview and editor, S3 endpoint and prefix, per-connection caches, credential storage, UNC reads, validation, compact layout, discard and removal'
  }
  if($Suite -ne 'Remote'){
  Navigate $w 'NavBrowse'
  Invoke-BrowserMenu $w 'BrowserClose'
  foreach($id in @('BrowserMount','BrowserClose','BrowserVerify','BrowserExtractSelected','BrowserExtractAll','BrowserOpenUnc','BrowserCopyUnc')) {
    Assert-BrowserMenuEnabled $w $id $false
  }
  if((Control $w 'UpDirectory' $false).Current.IsEnabled){throw 'Closed archive navigation remains enabled'}
  Close-Gui
  if([IO.File]::ReadAllText($unc+'\extra.txt') -ne 'second selected file'){throw 'GUI exit stopped UNC service'}
  }else{Close-Gui}
  & $cli unc-stop;if($LASTEXITCODE){throw 'UNC stop failed'}
  if($Suite -ne 'Remote'){
    $null=Wait-Until {!([IO.Directory]::Exists($unc))} 'UNC released'
    Write-Host "PASS $Language archive GUI and background persistence"
  }
  if($Suite -ne 'Archive'){Write-Host "PASS $Language remote connection UI and mounted filesystem operations"}
}finally{
  if($p -and !$p.HasExited){$p.CloseMainWindow()|Out-Null;if(!$p.WaitForExit(5000)){$p.Kill()}}
  & $cli unc-stop
  if($remoteServer -and !$remoteServer.HasExited){$remoteServer.Kill();$remoteServer.WaitForExit()}
  if($s3Server -and !$s3Server.HasExited){$s3Server.Kill();$s3Server.WaitForExit()}
  if($null -ne $remoteBackup){[IO.File]::WriteAllBytes($remoteSettings,$remoteBackup)}elseif(Test-Path $remoteSettings){Remove-Item -LiteralPath $remoteSettings -Force}
  if($null -ne $backup){[IO.File]::WriteAllBytes($settings,$backup)}elseif(Test-Path $settings){Remove-Item -LiteralPath $settings -Force}
  Remove-Item $root -Recurse -Force -ErrorAction SilentlyContinue
}
