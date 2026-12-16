#include "Settings.h"
#include "messages.h"

#include <gui/font.h>
#include <gui/layoutview.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The formats to choose from; the first one is the default */
static const char* const g_apzTimeFormats[] = { "%-H:%M", "%-H:%M:%S", "%-I:%M", "%-I:%M:%S" };
static const char* const g_apzDateFormats[] = { "%a %b %e, %Y", "%b %e, %Y", "%e %b %Y", "%m/%e/%Y", "%e.%m.%Y" };

ClockSettings::ClockSettings()
{
	SetFile("Clock");
	Font::GetDefaultFont(DEFAULT_FONT_REGULAR,&sDefaultFont);
}

String ClockSettings::GetTimeFormat() const
{
	return GetString("time_format",g_apzTimeFormats[0]);
}

String ClockSettings::GetDateFormat() const
{
	return GetString("date_format",g_apzDateFormats[0]);
}

String ClockSettings::GetFontFamily() const
{
	return GetString("font",sDefaultFont.m_cFamily.c_str());
}

float ClockSettings::GetFontSize() const
{
	return GetFloat("size",sDefaultFont.m_vSize);
}

Color32_s ClockSettings::GetTextColor() const
{
	return GetColor32("color",Color32_s(0,0,0));
}

bool ClockSettings::GetFrame() const
{
	return GetBool("frame",true);
}

String FormatNow( const String& zFormat )
{
	char zBuffer[256];
	time_t nTime = time(NULL);

	strftime(zBuffer,sizeof(zBuffer),zFormat.c_str(),localtime(&nTime));
	return zBuffer;
}

/* Selects the format in the menu that was filled from the same list */
static void SelectFormat(DropdownMenu* pcMenu,const char* const* apzFormats,const String& zFormat)
{
	for (int i=0; i<pcMenu->GetItemCount(); i++)
	{
		if (zFormat == apzFormats[i])
			pcMenu->SetSelection(i);
	}
}

static void SelectItem(DropdownMenu* pcMenu,const String& zItem)
{
	for (int i=0; i<pcMenu->GetItemCount(); i++)
	{
		if (pcMenu->GetItem(i) == zItem)
			pcMenu->SetSelection(i);
	}
}

DockClockSettings::DockClockSettings(const ClockSettings& cSettings,const Messenger& cPluginMessenger) :
	Window(Rect(0,0,550,150),"clock_settings","Clock Settings..."), cPlugin(cPluginMessenger), cSelf(this)
{
	pcColorRequester = NULL;

	Layout();
	ShowSettings(cSettings);
}

DockClockSettings::~DockClockSettings()
{
	/* It sends its messages to this window */
	if (pcColorRequester != NULL)
		pcColorRequester->Terminate();
}

void DockClockSettings::ShowSettings(const ClockSettings& cSettings)
{
	String zSize;

	SelectFormat(pcTimeDrop,g_apzTimeFormats,cSettings.GetTimeFormat());
	SelectFormat(pcDateDrop,g_apzDateFormats,cSettings.GetDateFormat());
	SelectItem(pcFontTypeDrop,cSettings.GetFontFamily());
	zSize.Format("%.1f",cSettings.GetFontSize());
	SelectItem(pcFontSizeDrop,zSize);
	pcFontColorButton->SetColor(cSettings.GetTextColor());
	pcFrameCheck->SetValue(cSettings.GetFrame());
}

bool DockClockSettings::OkToQuit()
{
	/* The clock ends this window */
	cPlugin.SendMessage(M_CANCEL);
	return false;
}

void DockClockSettings::Layout()
{
	LayoutView* pcLayoutView = new LayoutView(GetBounds(),"settings_layout",NULL);
	
	VLayoutNode* pcRoot = new VLayoutNode("root_node");

	pcRoot->SetBorders(Rect(10,5,10,5));
	
	HLayoutNode* pcButtonNode = new HLayoutNode("button_node");
	pcButtonNode->AddChild(new Button(Rect(),"but_ok","_Save",new Message(M_APPLY)));
	pcButtonNode->AddChild(new HLayoutSpacer("",10,10));
	pcButtonNode->AddChild(new Button(Rect(),"but_default","_Default",new Message(M_DEFAULT)));
	pcButtonNode->AddChild(new HLayoutSpacer("",10,10));	
	pcButtonNode->AddChild(new Button(Rect(),"but_cancel","_Cancel",new Message(M_CANCEL)));

	HLayoutNode* pcFontNode = new HLayoutNode("font_node");
	pcFontNode->SetHAlignment(os::ALIGN_LEFT);
	pcFontNode->AddChild(new StringView(Rect(),"font_string","Font:"));
	pcFontNode->AddChild(new HLayoutSpacer("",5,5));
	
	pcFontTypeDrop = new DropdownMenu(Rect(),"DDMType");//,CF_FOLLOW_ALL);
	pcFontTypeDrop->SetMaxPreferredSize(15);
	pcFontTypeDrop->SetMinPreferredSize(15);
	pcFontTypeDrop->SetReadOnly(true);
	SetFontTypes();
	pcFontNode->AddChild(pcFontTypeDrop);
	pcFontNode->AddChild(new HLayoutSpacer("",2,2));
	pcFontNode->AdjustPrefSize( new Point(550,20),new Point(550,20));
	pcFontSizeDrop = new DropdownMenu(Rect(),"DDMSize");//,CF_FOLLOW_ALL);
	pcFontSizeDrop->SetMaxPreferredSize(15);
	pcFontSizeDrop->SetMinPreferredSize(15);
	pcFontSizeDrop->SetReadOnly(true);

	for (int i=5; i<=28; i++)
	{
		String zItem;
		zItem.Format("%d.0",i);
		pcFontSizeDrop->AppendItem(zItem);
		zItem.Format("%d.5",i);
		pcFontSizeDrop->AppendItem(zItem);
	}
	
	pcFontNode->AddChild(pcFontSizeDrop);
	pcFontNode->AddChild(new HLayoutSpacer("",2,2));
	pcFontNode->AddChild(pcFontColorButton = new ColorButton(Rect(),"color",new Message(M_CHOOSE_COLOR),Color32_s(0,0,0)));
	
	HLayoutNode* pcTimeNode = new HLayoutNode("time_node");
	pcTimeNode->AdjustPrefSize( new Point(550,20),new Point(550,20));	
	pcTimeNode->SetHAlignment(os::ALIGN_LEFT);	
	pcTimeNode->AddChild(new StringView(Rect(),"time_string","Display Time As:"));
	pcTimeNode->AddChild(new HLayoutSpacer("",5,5));
	pcTimeNode->AddChild(pcTimeDrop = new DropdownMenu(Rect(),"DDMTime",CF_FOLLOW_ALL));
	pcTimeDrop->SetMaxPreferredSize(15);
	pcTimeDrop->SetMinPreferredSize(15);
	pcTimeDrop->SetReadOnly(true);
	for (const char* pzFormat : g_apzTimeFormats)
		pcTimeDrop->AppendItem(FormatNow(pzFormat));
	
	HLayoutNode* pcDateNode = new HLayoutNode("date_node");
	pcDateNode->AdjustPrefSize( new Point(550,20),new Point(550,20));	
	pcDateNode->SetHAlignment(os::ALIGN_LEFT);	
	pcDateNode->AddChild(new StringView(Rect(),"date_string","Display Date As:"));
	pcDateNode->AddChild(new HLayoutSpacer("",5,5));
	pcDateNode->AddChild(pcDateDrop = new DropdownMenu(Rect(),"DDMDate",CF_FOLLOW_ALL));
	pcDateDrop->SetMaxPreferredSize(15);
	pcDateDrop->SetMinPreferredSize(15);
	pcDateDrop->SetReadOnly(true);
	for (const char* pzFormat : g_apzDateFormats)
		pcDateDrop->AppendItem(FormatNow(pzFormat));
	
	pcRoot->AddChild(pcFontNode);
	pcRoot->AddChild(new VLayoutSpacer("",5,5));
	pcRoot->AddChild(pcTimeNode);
	pcRoot->AddChild(new VLayoutSpacer("",5,5));
	pcRoot->AddChild(pcDateNode);
	pcRoot->AddChild(new VLayoutSpacer("",5,5));
	pcRoot->AddChild(pcFrameCheck = new CheckBox(Rect(),"frame","Draw Frame Around Clock",NULL));		
	pcRoot->AddChild(pcButtonNode);
	pcRoot->AddChild(new VLayoutSpacer("",5,5));
	
	pcRoot->SameWidth("DDMDate","DDMTime",NULL);
	pcRoot->SameWidth("but_ok","but_cancel","but_default",NULL);
	pcRoot->SameHeight("but_ok","but_cancel","but_default",NULL);
	
	pcLayoutView->SetRoot(pcRoot);
	AddChild(pcLayoutView);	
}

void DockClockSettings::HandleMessage(Message* pcMessage)
{
	switch (pcMessage->GetCode())
	{
		case M_CHOOSE_COLOR:
		{
			/* It hides itself when it is done, and is used again */
			if (pcColorRequester == NULL)
			{
				pcColorRequester = new ColorRequester(&cSelf);
				pcColorRequester->CenterInWindow(this);
			}
			pcColorRequester->Lock();
			pcColorRequester->SetColor(pcFontColorButton->GetColor());
			pcColorRequester->Unlock();
			pcColorRequester->Show(true);
			pcColorRequester->MakeFocus();
			break;
		}
		
		case M_COLOR_REQUESTED:
		{
			Color32_s cTextColor;
			if (pcMessage->FindColor32("color",&cTextColor) == 0)
				pcFontColorButton->SetColor(cTextColor);
			break;
		}
		
		case M_CANCEL:
			OkToQuit();
			break;
			
		case M_APPLY:
			SendSettings();
			break;
		
		case M_DEFAULT:
			ShowSettings(ClockSettings());
			break;

		default:
			Window::HandleMessage(pcMessage);
			break;
	}
}

void DockClockSettings::SendSettings()
{
	Message cMsg(M_APPLY);
	cMsg.AddString("font",pcFontTypeDrop->GetCurrentString());
	cMsg.AddFloat("size",atof(pcFontSizeDrop->GetCurrentString().c_str()));
	cMsg.AddColor32("color",pcFontColorButton->GetColor());
	if (pcTimeDrop->GetSelection() >= 0)
		cMsg.AddString("time_format",g_apzTimeFormats[pcTimeDrop->GetSelection()]);
	if (pcDateDrop->GetSelection() >= 0)
		cMsg.AddString("date_format",g_apzDateFormats[pcDateDrop->GetSelection()]);
	cMsg.AddBool("frame",pcFrameCheck->GetValue().AsBool());
	cPlugin.SendMessage(&cMsg);
}

void DockClockSettings::SetFontTypes()
{
	char zFontFamily[FONT_FAMILY_LENGTH];
	char zFontStyle[FONT_STYLE_LENGTH];
	int nFamilyCount = Font::GetFamilyCount();
	int nStyleCount;
	uint32_t nFlags;

	for(int i=0; i<nFamilyCount; i++)
	{
		if (Font::GetFamilyInfo(i, zFontFamily) == 0)
		{
			if (strcmp(zFontFamily,"Dingbats") != 0)
			{
				nStyleCount = Font::GetStyleCount(zFontFamily);
			
				for (int j=0; j<nStyleCount; j++)
				{
					if (Font::GetStyleInfo(zFontFamily,j,zFontStyle,&nFlags) == 0 && ( ( strcmp(zFontStyle,"Regular") == 0 ) || ( strcmp(zFontStyle,"Roman") == 0 ) || ( strcmp(zFontStyle,"Book") == 0 ) ) )
					{
						pcFontTypeDrop->AppendItem(zFontFamily);
					}
				}
			}
		}
	}
}
