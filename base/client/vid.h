// vid.h -- video driver defs

typedef struct vrect_s
{
	int				x,y,width,height;
} vrect_t;

typedef struct
{
	int		width;		
	int		height;
} viddef_t;

extern	viddef_t	viddef;				// global video state

// Video module initialisation etc
void	VID_Init (void);
void	VID_Shutdown (void);
void	VID_CheckChanges (void);

//for setting some of the more complicated refresh settings.
//takes a paramter from 0.5f to 2.0f, with 2.0f being brightest.
void    VID_SetGamma(float gamma);
// the menu's brightness (0.5 .. 2.0) and vid_gamma, both ways
float   VID_GammaFromBrightness(float brightness);
float   VID_BrightnessFromGamma(float gamma);

void	VID_MenuInit( void );
void	VID_MenuDraw( void );
const char *VID_MenuKey( int );

